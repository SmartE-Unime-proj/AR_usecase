#!/usr/bin/env bb
;; Mock BeastTagXR device services, over plain HTTP on loopback addresses, for
;; development and the demo checklist. State lives in memory until restart.
;;
;; Imitates the S4T backend (docs/api-s4t.md). The btxr flavor (docs/api.md)
;; was removed with that protocol (D-116).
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

(ns mock-service
  (:require [babashka.cli :as cli]
            [babashka.fs :as fs]
            [cheshire.core :as json]
            [clojure.string :as str]
            [org.httpkit.server :as http]))

(def project-root (-> *file* fs/absolutize fs/parent fs/parent str))

(def cli-spec
  {:host  {:default "127.0.0.1" :desc "Listen address (loopback only)"}
   :port  {:default 8892 :coerce :long :desc "Twin API listen port"}
   :auth-port {:default 5001 :coerce :long :desc "Keystone listen port"}
   :token-ttl {:default 3600 :coerce :long :desc "Token lifetime in seconds"}
   :data  {:desc "Data file (default: scripts/mock-s4t-data.json)"}
   :delay-ms {:default 0 :coerce :long :desc "Extra delay for every response"}
   :help  {:coerce :boolean :alias :h :desc "Show help"}})

(def loopback-hosts #{"127.0.0.1" "localhost" "::1"})

(defn log [& parts]
  (binding [*out* *err*] (println (str "mock-service: " (str/join " " parts)))))

(defn json-response [status body]
  {:status status
   :headers {"Content-Type" "application/json; charset=utf-8"}
   :body (json/generate-string body)})

(defonce state (atom nil)) ; {:twins {uuid twin} :tokens {token {...}} :writes n}

;; ---- S4T (docs/api-s4t.md) --------------------------------------------------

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
(def uuid-re #"[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}")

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

(defn -main [args]
  (let [opts (cli/parse-opts args {:spec cli-spec})]
    (when (:help opts)
      (println "Usage: scripts/mock-service.bb [options]\n")
      (println (cli/format-opts {:spec cli-spec}))
      (System/exit 0))
    (when (:flavor opts)
      (log "--flavor was removed: only the S4T backend is imitated (D-116)")
      (System/exit 2))
    (when-not (loopback-hosts (:host opts))
      (log "refusing to listen on a non-loopback address:" (:host opts))
      (System/exit 2))
    (let [opts (update opts :data #(or % (str (fs/path project-root "scripts" "mock-s4t-data.json"))))
          data (json/parse-string (slurp (:data opts)) true)]
      (run-s4t opts data)
      @(promise))))

(-main *command-line-args*)
