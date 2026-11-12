#!/usr/bin/env bb
;; Mock BeastTagXR device service (docs/api.md 9).
;;
;; Serves the health probe, marker resolution and device lookup from a JSON
;; data file over plain HTTP on a loopback address, for development and the
;; demo checklist. Run the client with network.development_mode and a
;; loopback base_url, for example config/beasttagxr.mock.json.
;;
;; Authentication: any non-empty bearer token is accepted, except "expired",
;; which returns 401 token_expired. With --token, only that exact token is
;; accepted.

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

(defn device-response [data device-id]
  (if-let [device (get-in data [:devices (keyword device-id)])]
    (let [{:keys [delay_ms raw]} (:_mock device)]
      (when (and delay_ms (pos? delay_ms))
        (Thread/sleep (long delay_ms)))
      (if raw
        {:status 200 :headers {"Content-Type" "application/json"} :body raw}
        (json-response 200 (dissoc device :_mock))))
    (error-response 404 "device_not_found" (str "No device with id " device-id))))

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
      (device-response data (second (re-matches #"/devices/(.+)" uri)))

      (and (= method :post) (= uri "/action-invocations"))
      (error-response 501 "not_implemented" "Action invocation arrives in phase 3")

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
      (http/run-server (handler opts data) {:ip (:host opts) :port (:port opts)})
      (log (format "listening on http://%s:%d with %d markers and %d devices from %s"
                   (:host opts) (:port opts) (count (:markers data)) (count (:devices data)) (:data opts)))
      @(promise))))

(-main *command-line-args*)
