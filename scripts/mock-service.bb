#!/usr/bin/env bb
;; Mock BeastTagXR device services, over plain HTTP on loopback addresses, for
;; development and the demo checklist. State lives in memory until restart.
;;
;; --flavor s4t (default): imitates the S4T backend (docs/api-s4t.md).
;;   Keystone on --auth-port (default 5001):
;;     POST /v3/auth/tokens   password login; 201 + X-Subject-Token, 401 for
;;                            wrong credentials (users/projects in the data file)
;;     POST /mock/revoke-all  mock only: invalidates every issued token
;;   Twin API on --port (default 8892); tokens go in X-Auth-Token and expire
;;   after --token-ttl seconds:
;;     GET    /health                           no token needed; counters
;;     GET    /twin/by-short-id/{room}/{id}     short ID -> uuid (draft: not in
;;                                              the real service yet)
;;     GET    /twin/{uuid}/status               reported, desired, property states
;;     POST   /twin/{uuid}/desired              {"properties": {...}}; all or
;;                                              nothing, 422 with details, 409 if
;;                                              the device never reported
;;     DELETE /twin/{uuid}/desired/{property}   withdraws one desired value
;;   Per-twin "_mock": desired_age_s, converge_ms (reported follows desired
;;   after that delay; absent means never), delay_ms, raw.
;;   Run the client with config/beasttagxr.mock.json.
;;
;; --flavor btxr: the docs/api.md contract (docs/api.md 9): health probe,
;; marker resolution, device lookup and action invocation. Run the client with
;; config/beasttagxr.mock-btxr.json.
;;
;; btxr authentication: any non-empty bearer token is accepted, except
;; "expired", which returns 401 token_expired. With --token, only that exact
;; token is accepted.
;;
;; btxr actions (docs/api.md 6): version binding, a 10-minute idempotency store,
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
  {:flavor {:default "s4t" :desc "API to imitate: s4t (Keystone + Twin API) or btxr (docs/api.md)"}
   :host  {:default "127.0.0.1" :desc "Listen address (loopback only)"}
   :port  {:coerce :long :desc "Listen port (default: 8892 for s4t, 8765 for btxr)"}
   :auth-port {:default 5001 :coerce :long :desc "s4t: Keystone listen port"}
   :token-ttl {:default 3600 :coerce :long :desc "s4t: token lifetime in seconds"}
   :data  {:desc "Data file (default: scripts/mock-s4t-data.json or scripts/mock-service-data.json)"}
   :token {:coerce :string :desc "btxr: accept only this bearer token (default: any non-empty token)"}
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

;; ---- S4T flavor (docs/api-s4t.md) -------------------------------------------

(defn s4t-error
  "Twin API errors are a bare string under \"error\"."
  [status message]
  (json-response status {:error message}))

(defn keystone-error [status title message]
  (json-response status {:error {:code status :title title :message message}}))

(def keystone-unauthorized
  (keystone-error 401 "Unauthorized" "The request you have made requires authentication."))

(def keystone-time
  (-> (java.time.format.DateTimeFormatter/ofPattern "yyyy-MM-dd'T'HH:mm:ss.SSSSSS'Z'")
      (.withZone java.time.ZoneOffset/UTC)))

(defn new-token
  "An opaque token shaped like a Keystone Fernet token."
  []
  (let [bytes (byte-array 132)]
    (.nextBytes (java.security.SecureRandom.) bytes)
    (str "gAAAAAB" (.encodeToString (.withoutPadding (java.util.Base64/getUrlEncoder)) bytes))))

(defn domain-ref [domain-name]
  {:id (str/lower-case domain-name) :name domain-name})

(defn login-response
  "POST /v3/auth/tokens with the password method and a project scope."
  [keystone ttl-s raw-body]
  (let [body (try (json/parse-string raw-body true) (catch Exception _ nil))
        identity (get-in body [:auth :identity])
        user (get-in identity [:password :user])
        project (get-in body [:auth :scope :project])]
    (if-not (and (some #{"password"} (:methods identity))
                 (string? (:name user)) (string? (:password user)) (string? (:name project)))
      (keystone-error 400 "Bad Request" "Expecting to find password credentials and a project scope.")
      (let [user-domain (get-in user [:domain :name] "Default")
            project-domain (get-in project [:domain :name] "Default")
            account (some #(when (and (= (:name %) (:name user))
                                      (= (:domain % "Default") user-domain)
                                      (= (:password %) (:password user)))
                             %)
                          (:users keystone))
            scope (some #(when (and (= (:name %) (:name project)) (= (:domain % "Default") project-domain)) %)
                        (:projects keystone))]
        (if-not (and account scope (some #{(:name scope)} (:projects account)))
          keystone-unauthorized
          (let [token (new-token)
                issued (java.time.Instant/now)
                expires (.plusSeconds issued ttl-s)]
            (swap! state assoc-in [:tokens token] {:user (:name account) :expires-ms (.toEpochMilli expires)})
            (log "login" (:name account) "project" (:name scope) "expires" (.format keystone-time expires))
            {:status 201
             :headers {"Content-Type" "application/json" "X-Subject-Token" token}
             :body (json/generate-string
                    {:token {:methods ["password"]
                             :user {:id (:id account) :name (:name account) :domain (domain-ref user-domain)}
                             :project {:id (:id scope) :name (:name scope) :domain (domain-ref project-domain)}
                             :roles (mapv (fn [r] {:id (str "role-" r) :name r}) (:roles account ["member"]))
                             :issued_at (.format keystone-time issued)
                             :expires_at (.format keystone-time expires)
                             :catalog []}})}))))))

(defn keystone-route [data opts req]
  (let [method (:request-method req)
        uri (:uri req)]
    (cond
      (and (= method :post) (= uri "/v3/auth/tokens"))
      (login-response (:keystone data) (:token-ttl opts) (some-> (:body req) slurp))

      (and (= method :post) (= uri "/mock/revoke-all"))
      (let [n (count (:tokens @state))]
        (swap! state assoc :tokens {})
        (log "revoked" n "tokens")
        {:status 204})

      :else (keystone-error 404 "Not Found" (str "Could not find " uri)))))

(defn token-problem
  "Why the X-Auth-Token is not accepted, or nil."
  [req]
  (let [token (get-in req [:headers "x-auth-token"])
        entry (get-in @state [:tokens token])]
    (cond
      (str/blank? token) "missing token"
      (nil? entry) "invalid token"
      (< (:expires-ms entry) (System/currentTimeMillis)) "token expired"
      :else nil)))

(defn same-value? [a b]
  (if (and (number? a) (number? b)) (== a b) (= a b)))

(defn converge
  "Applies every convergence that is due: reported takes the desired value
  converge_ms after it was set."
  [twin now]
  (reduce-kv (fn [t prop value]
               (let [delay (get-in t [:_mock :converge_ms prop])
                     at (get-in t [:set-at prop])]
                 (if (and delay at (>= now (+ at delay)) (not (same-value? (get-in t [:reported prop]) value)))
                   (-> t (assoc-in [:reported prop] value) (update :revision inc))
                   t)))
             twin
             (:desired twin)))

(defn twin-properties [twin now]
  (vec (for [[prop desired] (sort-by (comp name key) (:desired twin))]
         (let [has-reported (contains? (:reported twin) prop)
               reported (get-in twin [:reported prop])
               converged (and has-reported (same-value? reported desired))
               seconds (/ (- now (get-in twin [:set-at prop] now)) 1000.0)]
           {:property (name prop)
            :desired desired
            :reported reported
            :has_reported has-reported
            :state (cond converged "converged"
                         (<= seconds (:confirm_timeout twin 60)) "pending"
                         :else "unconfirmed")
            :pending_seconds (when-not converged (/ (Math/round (* seconds 10.0)) 10.0))}))))

(defn twin-status-body
  "Every top-level field is always present; some may be null."
  [twin now]
  (-> (merge {:name nil :board_type nil :profile nil :revision nil :reported {} :desired {} :allowed {}
              :can_write false :confirm_timeout 60.0}
             (select-keys twin [:uuid :name :board_type :profile :revision :reported :desired :allowed
                                :can_write :confirm_timeout]))
      (update :confirm_timeout double)
      (assoc :properties (twin-properties twin now))))

(defn current-twin
  "The twin with due convergences applied, or nil."
  [uuid]
  (let [now (System/currentTimeMillis)
        k (keyword uuid)]
    (when (get-in @state [:twins k])
      (get-in (swap! state update-in [:twins k] converge now) [:twins k]))))

(defn twin-status-response [uuid]
  (if-let [twin (current-twin uuid)]
    (let [{:keys [delay_ms raw]} (:_mock twin)]
      (when (and delay_ms (pos? delay_ms))
        (Thread/sleep (long delay_ms)))
      (if raw
        {:status 200 :headers {"Content-Type" "application/json"} :body raw}
        (json-response 200 (twin-status-body twin (System/currentTimeMillis)))))
    (s4t-error 404 "board has no twin")))

(def property-re #"[A-Za-z_][A-Za-z0-9_]{0,63}")

(defn value-problem
  "Why value does not satisfy the allowlist rule, or nil. A boolean is never
  accepted as a number."
  [rule value]
  (let [type-ok (case (:type rule)
                  "integer" (and (integer? value) (not (boolean? value)))
                  "number" (and (number? value) (not (boolean? value)))
                  "boolean" (boolean? value)
                  "string" (string? value)
                  false)]
    (cond
      (nil? rule) "not allowed on this board"
      (not type-ok) (str "must be of type " (:type rule))
      (and (number? value) (:min rule) (< value (:min rule))) (str "must be at least " (:min rule))
      (and (number? value) (:max rule) (> value (:max rule))) (str "must be at most " (:max rule))
      (and (:enum rule) (not (some #(same-value? % value) (:enum rule))))
      (str "must be one of " (str/join ", " (:enum rule)))
      (and (string? value) (> (count value) (:max_length rule 256)))
      (str "must be at most " (:max_length rule 256) " characters")
      :else nil)))

(defn correlation-id [] (str (java.util.UUID/randomUUID)))

(defn write-check
  "The error response for a write to this twin, or nil."
  [twin]
  (cond
    (nil? twin) (s4t-error 404 "board has no twin")
    (not (:can_write twin)) (s4t-error 403 "token lacks a write role")))

(defn desired-response
  "POST /twin/{uuid}/desired: {\"properties\": {...}}, all or nothing."
  [uuid raw-body]
  (let [body (when (and raw-body (<= (count raw-body) 65536))
               (try (json/parse-string raw-body) (catch Exception _ nil)))
        props (get body "properties")
        twin (current-twin uuid)]
    (cond
      (not (and (map? body) (map? props) (seq props))) (s4t-error 400 "body must be {\"properties\": {...}}")
      (some #(not (re-matches property-re %)) (keys props)) (s4t-error 400 "invalid property name")
      (write-check twin) (write-check twin)
      (empty? (:reported twin)) (s4t-error 409 "device has never reported")
      :else
      (let [problems (into (sorted-map)
                           (keep (fn [[prop value]]
                                   (when-let [p (value-problem (get-in twin [:allowed (keyword prop)]) value)]
                                     [prop p])))
                           props)]
        (if (seq problems)
          (json-response 422 {:error "refused" :details problems})
          (let [now (System/currentTimeMillis)
                k (keyword uuid)
                kprops (update-keys props keyword)
                twin (get-in (swap! state (fn [s]
                                            (-> s
                                                (update :writes inc)
                                                (update-in [:twins k]
                                                           #(-> %
                                                                (update :desired merge kprops)
                                                                (update :set-at merge
                                                                        (zipmap (keys kprops) (repeat now)))
                                                                (update :revision inc))))))
                             [:twins k])]
            (log "desired" uuid (str/join "," (keys props)) "revision" (:revision twin))
            (json-response 200 {:ok true :correlation_id (correlation-id) :properties props})))))))

(defn clear-response
  "DELETE /twin/{uuid}/desired/{property}: withdraws one desired value."
  [uuid prop]
  (let [twin (current-twin uuid)
        k (keyword uuid)
        p (keyword prop)]
    (cond
      (not (re-matches property-re prop)) (s4t-error 400 "invalid property name")
      (write-check twin) (write-check twin)
      (not (contains? (:desired twin) p)) (s4t-error 404 "nothing desired for this property")
      :else
      (do (swap! state (fn [s]
                         (-> s
                             (update :writes inc)
                             (update-in [:twins k] #(-> %
                                                        (update :desired dissoc p)
                                                        (update :set-at dissoc p)
                                                        (update :revision inc))))))
          (log "cleared" uuid prop)
          (json-response 200 {:ok true :correlation_id (correlation-id) :property prop})))))

(defn health-body []
  (let [writes (:writes @state 0)]
    {:ok true :audit_queue true :writes writes :records writes :record_failures 0}))

(def scope-re #"[A-Za-z0-9._-]{1,64}")

(defn twin-route [data req]
  (let [method (:request-method req)
        uri (:uri req)]
    (if (and (= method :get) (= uri "/health"))
      (json-response 200 (health-body))
      (if-let [problem (token-problem req)]
        (s4t-error 401 problem)
        (if-let [[_ room id] (and (= method :get) (re-matches #"/twin/by-short-id/([^/]+)/([^/]+)" uri))]
          (cond
            (not (re-matches scope-re room)) (s4t-error 400 "invalid room")
            (not (re-matches #"\d{1,10}" id)) (s4t-error 400 "invalid short id")
            :else (if-let [uuid (get-in data [:rooms (keyword room) (keyword id)])]
                    (json-response 200 {:short_id (parse-long id)
                                        :room room
                                        :uuid uuid
                                        :name (get-in @state [:twins (keyword uuid) :name])})
                    (s4t-error 404 "no twin with this short id")))
          (if-let [[_ uuid action _ prop] (re-matches #"/twin/([^/]+)/(status|desired)(/([^/]+))?" uri)]
            (cond
              (not (re-matches uuid-re uuid)) (s4t-error 400 "invalid uuid")
              (and (= method :get) (= action "status") (nil? prop)) (twin-status-response uuid)
              (and (= method :post) (= action "desired") (nil? prop))
              (desired-response uuid (some-> (:body req) slurp))
              (and (= method :delete) (= action "desired") prop) (clear-response uuid prop)
              :else (s4t-error 405 "method not allowed"))
            (s4t-error 404 "not found")))))))

(defn initial-twin
  "Adds the set-time of every desired value from _mock.desired_age_s."
  [now twin]
  (assoc twin :set-at (into {}
                            (map (fn [prop]
                                   [prop (- now (* 1000 (get-in twin [:_mock :desired_age_s prop] 0)))]))
                            (keys (:desired twin)))))

(defn logged-handler
  "Wraps a route with the global delay and a log line. Never logs headers or
  bodies: they carry tokens and passwords."
  [opts tag route]
  (fn [req]
    (let [start (System/nanoTime)
          response (do (when (pos? (:delay-ms opts)) (Thread/sleep (long (:delay-ms opts))))
                       (route req))]
      (log tag (str/upper-case (name (:request-method req))) (:uri req) "->" (:status response)
           (format "(%.1f ms)" (/ (- (System/nanoTime) start) 1e6)))
      response)))

(defn run-s4t [opts data]
  (let [now (System/currentTimeMillis)
        twins (update-vals (:twins data) #(initial-twin now %))]
    (reset! state {:twins twins :tokens {} :writes 0})
    (http/run-server (logged-handler opts "keystone" #(keystone-route data opts %))
                     {:ip (:host opts) :port (:auth-port opts)})
    (http/run-server (logged-handler opts "twin" #(twin-route data %))
                     {:ip (:host opts) :port (:port opts)})
    (log (format "s4t: keystone on http://%s:%d, twin API on http://%s:%d with %d twins from %s"
                 (:host opts) (:auth-port opts) (:host opts) (:port opts) (count twins) (:data opts)))))

(defn run-btxr [opts data]
  (reset! state {:devices (:devices data) :invocations {}})
  (http/run-server (handler opts data) {:ip (:host opts) :port (:port opts)})
  (log (format "btxr: listening on http://%s:%d with %d markers and %d devices from %s"
               (:host opts) (:port opts) (count (:markers data)) (count (:devices data)) (:data opts))))

(def flavor-defaults
  {"s4t" {:port 8892 :data "mock-s4t-data.json"}
   "btxr" {:port 8765 :data "mock-service-data.json"}})

(defn -main [args]
  (let [opts (cli/parse-opts args {:spec cli-spec})
        defaults (flavor-defaults (:flavor opts))]
    (when (:help opts)
      (println "Usage: scripts/mock-service.bb [options]\n")
      (println (cli/format-opts {:spec cli-spec}))
      (System/exit 0))
    (when-not defaults
      (log "unknown --flavor:" (:flavor opts) "(expected s4t or btxr)")
      (System/exit 2))
    (when-not (loopback-hosts (:host opts))
      (log "refusing to listen on a non-loopback address:" (:host opts))
      (System/exit 2))
    (let [opts (-> opts
                   (update :port #(or % (:port defaults)))
                   (update :data #(or % (str (fs/path project-root "scripts" (:data defaults))))))
          data (json/parse-string (slurp (:data opts)) true)]
      (if (= (:flavor opts) "s4t")
        (run-s4t opts data)
        (run-btxr opts data))
      @(promise))))

(-main *command-line-args*)
