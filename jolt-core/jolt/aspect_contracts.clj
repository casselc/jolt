(ns jolt.aspect-contracts
  "One compiler ABI for generated aspect helper calls.

  The weaver and every IR consumer derive helper shape from this table. This
  prevents a new advice contract from silently becoming opaque or incorrectly
  summarized in a later nanopass.

  It also holds the analyzer's two source annotations (entry metadata on a def
  and the jolt.aspects/__at marker), so jolt.analyzer only calls in."
  (:require [jolt.host :refer [form-sym? form-sym-name form-sym-ns form-map?
                               form-keyword? form-map-pairs]]))

(defn- reject [message] (throw (ex-info message {})))

(def entry-meta-keys
  #{:jolt.aspects/id :jolt.aspects/role :jolt.aspects/arity})

(defn entry-from-meta
  "The {:id :role :arity?} a def's namespaced aspect metadata declares, or nil."
  [m]
  (let [present (select-keys m entry-meta-keys)]
    (when (seq present)
      (let [id (:jolt.aspects/id present)
            role (:jolt.aspects/role present)
            arity (:jolt.aspects/arity present)]
        (when-not (keyword? id)
          (reject ":jolt.aspects/id metadata must be a keyword"))
        (when-not (keyword? role)
          (reject ":jolt.aspects/role metadata must be a keyword"))
        (when (and (some? arity)
                   (not (and (int? arity) (not (neg? arity)))))
          (reject ":jolt.aspects/arity metadata must be a non-negative integer"))
        (cond-> {:id id :role role}
          (some? arity) (assoc :arity arity))))))

(defn declared-meta
  "M, the metadata of a (def name) with no init, which cannot carry aspect
  entry metadata."
  [m]
  (when (entry-from-meta m)
    (reject "jolt aspect entry metadata requires an initialized function definition"))
  m)

(defn runtime-meta
  "A def's metadata without the compiler-only aspect entry keys."
  [m]
  (apply dissoc m entry-meta-keys))

(defn attach-entry
  "NODE, the :def analyzed from BASE-META, with its :aspect-entry."
  [node base-meta]
  (if-let [entry (entry-from-meta base-meta)]
    (do (when (not= :fn (get-in node [:init :op]))
          (reject "jolt aspect entry metadata requires a function definition"))
        (assoc node :aspect-entry entry))
    node))

(defn- marker-declaration [form]
  (when-not (form-map? form)
    (reject "jolt.aspects/at declaration must be a literal map"))
  (let [declaration
        (reduce
         (fn [result pair]
           (let [k (first pair) v (second pair)]
             (when-not (and (form-keyword? k)
                            (contains? #{:id :role} k))
               (reject (str "jolt.aspects/at unsupported declaration key: " k)))
             (when-not (form-keyword? v)
               (reject (str "jolt.aspects/at " k " must be a literal keyword")))
             (assoc result k v)))
         {}
         (form-map-pairs form))]
    (when-not (= #{:id :role} (set (keys declaration)))
      (reject "jolt.aspects/at declaration needs exactly :id and :role"))
    declaration))

(defn marker-form?
  "Is HEAD the qualified jolt.aspects/__at the `at` macro expands to?"
  [head]
  (and (form-sym? head) (= "jolt.aspects" (form-sym-ns head))
       (= "__at" (form-sym-name head))))

(defn analyze-marker
  "Cooperative expression marker: analyze the one call it wraps (ANALYZE-FORM
  is jolt.analyzer's own entry) and annotate it. Compiler-only: back ends never
  emit the fallback wrapper in an ordinary unwoven build."
  [analyze-form items]
  (when-not (= 3 (count items))
    (reject "jolt.aspects/at expects a declaration and one call expression"))
  (let [declaration (marker-declaration (nth items 1))
        node (analyze-form (nth items 2))]
    (when-not (= :invoke (:op node))
      (reject "jolt.aspects/at expression must analyze to a function call"))
    (when (:aspect-marker node)
      (reject "jolt.aspects/at cannot mark the same call more than once"))
    (assoc node :aspect-marker declaration)))

(def contracts
  {:proceed-v1
   {:helper-name "__invoke-instrumentation-around"
    :helper-argc 3
    :advice-index 0
    :join-point-index 1
    :operation-index 2
    :advice-argc 2
    :evaluated-args? false
    :replacement-args? false
    :control? false}

   :args-v1
   {:helper-name "__invoke-instrumentation-around"
    :helper-argc 4
    :advice-index 0
    :join-point-index 1
    :evaluated-args-index 2
    :operation-index 3
    :advice-argc 3
    :evaluated-args? true
    :replacement-args? false
    :control? false}

   :replace-args-v1
   {:helper-name "__invoke-instrumentation-around-replace-args"
    :helper-argc 4
    :advice-index 0
    :join-point-index 1
    :evaluated-args-index 2
    :operation-index 3
    :advice-argc 3
    :evaluated-args? true
    :replacement-args? true
    :control? false}

   :control-v1
   {:helper-name "__invoke-instrumentation-control"
    :helper-argc 4
    :advice-index 0
    :join-point-index 1
    :evaluated-args-index 2
    :operation-index 3
    :advice-argc 3
    :evaluated-args? true
    :replacement-args? true
    :control? true}})

(def contracted-provider-contracts
  "Contracts accepted in an explicit provider role map. :proceed-v1 remains
  the shorthand selected by a bare qualified advice symbol."
  #{:args-v1 :replace-args-v1 :control-v1})

(defn contract-spec [contract]
  (when-let [spec (get contracts contract)]
    (assoc spec
           :contract contract
           :helper-fqn (str "clojure.core/" (:helper-name spec)))))

(def helper-call-specs
  (into {}
        (map (fn [[contract spec]]
               [[(str "clojure.core/" (:helper-name spec))
                 (:helper-argc spec)]
                (assoc spec
                       :contract contract
                       :helper-fqn
                       (str "clojure.core/" (:helper-name spec)))])
             contracts)))

(def helper-fqns
  (set (map first (keys helper-call-specs))))

(defn helper-call-spec [helper-fqn argc]
  (get helper-call-specs [helper-fqn argc]))

(defn helper-fqn? [fqn]
  (contains? helper-fqns fqn))
