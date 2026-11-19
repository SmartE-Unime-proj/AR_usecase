#!/usr/bin/env bb
;; Mock BeastTagXR device service (docs/api.md 9).
;;
;; Serves the health probe, marker resolution, device lookup and action
;; invocation from a JSON data file over plain HTTP on a loopback address, for
;; development and the demo checklist. Device state lives in memory: actions
;; change it until the service restarts. Run the client with network.development_mode and a
;; loopback base_url, for example config/beasttagxr.mock.json.
;;
;; Authentication: any non-empty bearer token is accepted, except "expired",
;; which returns 401 token_expired. With --token, only that exact token is
;; accepted.
;;
;; Actions (docs/api.md 6): version binding, a 10-minute idempotency store,
;; and per-action "_mock" effects in the data file:
;;   "result"   "accepted" or "completed" (default "completed")
;;   "status"   new device status {code, severity, label}
;;   "enable"   / "disable"  action_instance_ids to switch
;;   "delay_ms" delay before the first answer; the action has already run, so a
;;              client timeout followed by a retry gets the recorded result at once
;;   "error"    {status, code, message}: reject instead of running

(ns mock-service
  (:require [babashka.cli :as cli]
            [babashka.fs :as fs]
            [cheshire.core :as json]
            [clojure.string :as str]
            [org.httpkit.server :as http]))

(def project-root (-> *file* fs/absolutize fs/parent fs/parent str))

(def cli-spec
  {:host  {:default "127.0.0.1" :desc "Listen address (loopback only)"}
   :port  {:default 8765 :coerce :long :desc "Listen port"}
   :data  {:default (str (fs/path project-root "scripts" "mock-service-data.json"))
           :desc "Data file with markers and devices"}
   :token {:coerce :string :desc "Accept only this bearer token (default: any non-empty token)"}
   :delay-ms {:default 0 :coerce :long :desc "Extra delay for every response"}
   :help  {:coerce :boolean :alias :h :desc "Show help"}})

(def loopback-hosts #{"127.0.0.1" "localhost" "::1"})

(defn log [& parts]
  (binding [*out* *err*] (println (str "mock-service: " (str/join " " parts)))))

(defn json-response [status body]
  {:status status
   :headers {"Content-Type" "application/json; charset=utf-8"}
   :body (json/generate-string body)})

(defn error-response [status code message & {:keys [retryable] :or {retryable false}}]
  (json-response status {:error {:code code
                                 :message message
                                 :retryable retryable
                                 :correlation_id (str "mock-" (subs (str (random-uuid)) 0 8))}}))

(defn bearer-token [req]
  (some->> (get-in req [:headers "authorization"])
           (re-matches #"(?i)Bearer\s+(\S+)")
           second))

(defn check-auth [req expected]
  (let [token (bearer-token req)]
    (cond
      (nil? token) (error-response 401 "unauthenticated" "Bearer token required")
      (= token "expired") (error-response 401 "token_expired" "Token has expired")
      (and expected (not= token expected)) (error-response 401 "unauthenticated" "Token not accepted")
      :else nil)))

(def idempotency-ms (* 10 60 1000))

;; {:devices {...} :invocations {client_request_id {:body .. :response .. :at ms}}}
(defonce state (atom nil))

(defn public-device
  "The device as sent to the client: without any _mock data."
  [device]
  (cond-> (dissoc device :_mock)
    (:actions device) (update :actions #(mapv (fn [a] (dissoc a :_mock)) %))))

(defn device-response [device-id]
  (if-let [device (get-in @state [:devices (keyword device-id)])]
    (let [{:keys [delay_ms raw]} (:_mock device)]
      (when (and delay_ms (pos? delay_ms))
        (Thread/sleep (long delay_ms)))
      (if raw
        {:status 200 :headers {"Content-Type" "application/json"} :body raw}
        (json-response 200 (public-device device))))
    (error-response 404 "device_not_found" (str "No device with id " device-id))))

(def uuid-re #"[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}")

(defn invocation-problem
  "Why the request body is malformed, or nil (docs/api.md 6.1)."
  [body]
  (let [{:keys [action_instance_id device_id expected_device_version client_request_id marker]} body]
    (cond
      (not (map? body)) "Body must be a JSON object"
      (not (string? action_instance_id)) "action_instance_id is required"
      (not (string? device_id)) "device_id is required"
      (not (integer? expected_device_version)) "expected_device_version must be an integer"
      (not (and (string? client_request_id) (re-matches uuid-re client_request_id)))
      "client_request_id must be a lowercase UUID"
      (not (and (map? marker) (string? (:site_id marker)) (string? (:family marker))
                (integer? (:tag_id marker))))
      "marker must have site_id, family and tag_id"
      :else nil)))

(defn now-iso []
  (str (.truncatedTo (java.time.Instant/now) java.time.temporal.ChronoUnit/SECONDS)))

(defn apply-action
  "Runs the action on the device. Returns [new-device response]."
  [device action body]
  (let [{:keys [result status enable disable]} (:_mock action)
        version (inc (:version device))
        enable (set enable)
        disable (set disable)
        device (cond-> (assoc device :version version :updated_at (now-iso))
                 status (assoc :status status)
                 true (update :actions
                              (fn [actions]
                                (mapv (fn [a]
                                        (cond-> (assoc a :expected_device_version version)
                                          (enable (:action_instance_id a)) (assoc :enabled true :disabled_reason nil)
                                          (disable (:action_instance_id a))
                                          (assoc :enabled false
                                                 :disabled_reason (or (:disabled_reason a) "Not available in the current state"))))
                                      actions))))]
    [device
     (json-response 200 (cond-> {:client_request_id (:client_request_id body)
                                 :device_id (:device_id device)
                                 :action_id (:action_id action)
                                 :result (or result "completed")
                                 :device_version version
                                 :state {:status_code (get-in device [:status :code])
                                         :status_label (get-in device [:status :label])}}
                          (:name device) (assoc :device_name (:name device))))]))

(defn decide
  "The response to a new invocation, and the updated devices."
  [devices body]
  (let [device-key (keyword (:device_id body))
        device (get devices device-key)
        action (some #(when (= (:action_instance_id %) (:action_instance_id body)) %) (:actions device))
        error (get-in action [:_mock :error])]
    (cond
      (nil? device) [devices (error-response 404 "device_not_found" (str "No device with id " (:device_id body)))]
      (nil? action) [devices (error-response 422 "action_unknown" "No such action on this device")]
      (not= (:version device) (:expected_device_version body))
      [devices (error-response 409 "device_version_mismatch" "Device state has changed; refresh and retry")]
      (not (:enabled action)) [devices (error-response 422 "action_disabled" (or (:disabled_reason action) "Action is disabled"))]
      error [devices (error-response (:status error 409) (:code error "device_state_conflict")
                                     (:message error "Device rejected the action"))]
      :else (let [[device response] (apply-action device action body)]
              [(assoc devices device-key device) response]))))

(defn invocation-response
  "POST /action-invocations with idempotency (docs/api.md 6.2). Returns the
  response and an optional delay to apply after recording it."
  [raw-body]
  (let [body (try (json/parse-string raw-body true) (catch Exception _ ::invalid))
        problem (if (= body ::invalid) "Body is not valid JSON" (invocation-problem body))]
    (if problem
      [(error-response 400 "invalid_request" problem) 0]
      (let [key (:client_request_id body)
            now (System/currentTimeMillis)
            outcome (atom nil)]
        (swap! state
               (fn [{:keys [devices invocations] :as st}]
                 (let [invocations (into {} (filter #(< (- now (:at (val %))) idempotency-ms)) invocations)
                       previous (get invocations key)]
                   (cond
                     (and previous (= (:body previous) body))
                     (do (reset! outcome [:replayed (:response previous)])
                         (assoc st :invocations invocations))
                     previous
                     (do (reset! outcome [:conflict (error-response 400 "invalid_request"
                                                                    "client_request_id reused with a different body")])
                         (assoc st :invocations invocations))
                     :else
                     (let [[devices response] (decide devices body)]
                       (reset! outcome [:new response])
                       (assoc st :devices devices
                              :invocations (assoc invocations key {:body body :response response :at now})))))))
        (let [[how response] @outcome
              action (some #(when (= (:action_instance_id %) (:action_instance_id body)) %)
                           (get-in @state [:devices (keyword (:device_id body)) :actions]))
              ;; Only the first run is slow, so a retry after a client
              ;; timeout gets the recorded result at once.
              delay-ms (if (= how :new) (get-in action [:_mock :delay_ms] 0) 0)]
          (log "action" (:action_instance_id body) "on" (:device_id body) "key" key (name how) "->" (:status response))
          [response delay-ms])))))

(defn marker-response [data site family tag-id]
  (if-let [binding (get-in data [:markers (keyword (str site "/" family "/" tag-id))])]
    (json-response 200 {:schema_version 1
                        :site_id site
                        :family family
                        :tag_id (parse-long tag-id)
                        :device_id (:device_id binding)
                        :binding_version (:binding_version binding 1)})
    (error-response 404 "marker_not_found" (str "Tag " tag-id " is not registered"))))

(defn route [data req]
  (let [method (:request-method req)
        uri (:uri req)]
    (cond
      (and (= method :get) (= uri "/health"))
      (json-response 200 {:schema_version 1 :status "ok"})

      (and (= method :get) (re-matches #"/sites/([A-Za-z0-9._-]{1,64})/markers/([A-Za-z0-9._-]{1,64})/(\d{1,10})" uri))
      (let [[_ site family tag-id] (re-matches #"/sites/([^/]+)/markers/([^/]+)/(\d+)" uri)]
        (marker-response data site family tag-id))

      (and (= method :get) (re-matches #"/devices/([A-Za-z0-9._-]{1,64})" uri))
      (device-response (second (re-matches #"/devices/(.+)" uri)))

      (and (= method :post) (= uri "/action-invocations"))
      (let [[response delay-ms] (invocation-response (some-> (:body req) slurp))]
        (when (pos? delay-ms)
          (Thread/sleep (long delay-ms)))
        response)

      :else (error-response 404 "not_found" (str "No route for " (str/upper-case (name method)) " " uri)))))

(defn handler [opts data]
  (fn [req]
    (let [start (System/nanoTime)
          response (or (check-auth req (:token opts))
                       (do (when (pos? (:delay-ms opts)) (Thread/sleep (long (:delay-ms opts))))
                           (route data req)))]
      ;; Never print the token or the Authorization header.
      (log (str/upper-case (name (:request-method req))) (:uri req) "->" (:status response)
           (format "(%.1f ms)" (/ (- (System/nanoTime) start) 1e6)))
      response)))

(defn -main [args]
  (let [opts (cli/parse-opts args {:spec cli-spec})]
    (when (:help opts)
      (println "Usage: scripts/mock-service.bb [options]\n")
      (println (cli/format-opts {:spec cli-spec}))
      (System/exit 0))
    (when-not (loopback-hosts (:host opts))
      (log "refusing to listen on a non-loopback address:" (:host opts))
      (System/exit 2))
    (let [data (json/parse-string (slurp (:data opts)) true)]
      (reset! state {:devices (:devices data) :invocations {}})
      (http/run-server (handler opts data) {:ip (:host opts) :port (:port opts)})
      (log (format "listening on http://%s:%d with %d markers and %d devices from %s"
                   (:host opts) (:port opts) (count (:markers data)) (count (:devices data)) (:data opts)))
      @(promise))))

(-main *command-line-args*)
