#!/usr/bin/env bb
;; Generates a printable A4 PDF of AprilTag markers.
;;
;; Tag bit layouts and codes are read from the AprilTag C sources pinned by
;; subprojects/apriltag.wrap, so the output matches what the detector decodes.
;; Rendering follows apriltag_to_image() from apriltag.c.
;;
;; Requires: babashka, rsvg-convert (gnome-base/librsvg), meson (only to fetch
;; the AprilTag sources if they are not yet present).

(ns make-tag-sheet
  (:require [babashka.cli :as cli]
            [babashka.fs :as fs]
            [babashka.process :as p]
            [clojure.string :as str]))

(def project-root (-> *file* fs/absolutize fs/parent fs/parent str))

(def page-w 210.0)
(def page-h 297.0)

(def cli-spec
  {:family  {:default "tag36h11" :desc "Tag family (tag36h11, tag25h9, tag16h5, tagStandard41h12)"}
   :ids     {:default "0-5" :coerce :string :desc "Tag IDs, e.g. 0-11 or 1,5,20-23"}
   :size    {:default 50.0 :coerce :double :desc "Tag size in mm (outer edge of the black border)"}
   :margin  {:default 12.0 :coerce :double :desc "Page margin in mm"}
   :site    {:default "" :coerce :string :desc "Optional site id printed in each label"}
   :output  {:default "apriltags.pdf" :desc "Output PDF path"}
   :source  {:desc "AprilTag source directory (default: subprojects/apriltag-*)"}
   :keep-svg {:coerce :boolean :desc "Keep the intermediate SVG pages next to the PDF"}
   :help    {:coerce :boolean :alias :h :desc "Show help"}})

(defn die [& msg]
  (binding [*out* *err*] (println (str "make-tag-sheet: " (apply str msg))))
  (System/exit 1))

;; ---------------------------------------------------------------------------
;; AprilTag family parsing

(defn find-source-dir [explicit]
  (or (some-> explicit fs/absolutize str)
      (some-> (fs/list-dir (fs/path project-root "subprojects") "apriltag-*") sort first str)
      (do
        (println "Fetching AprilTag sources with 'meson subprojects download apriltag' ...")
        (p/shell {:dir project-root} "meson" "subprojects" "download" "apriltag")
        (some-> (fs/list-dir (fs/path project-root "subprojects") "apriltag-*") sort first str))
      (die "AprilTag sources not found; pass --source DIR")))

(defn parse-family [dir family]
  (let [file (fs/path dir (str family ".c"))
        _ (when-not (fs/exists? file) (die "unknown family '" family "' (no " file ")"))
        src (slurp (str file))
        field (fn [k] (or (some-> (re-find (re-pattern (str "tf->" k " = (-?\\w+);")) src) second)
                          (die "cannot parse tf->" k " in " file)))
        coords (fn [axis]
                 (->> (re-seq (re-pattern (str "tf->bit_" axis "\\[(\\d+)\\] = (-?\\d+);")) src)
                      (map (fn [[_ i v]] [(parse-long i) (parse-long v)]))
                      (sort-by first)
                      (mapv second)))
        codes (->> (re-find #"(?s)codedata\[\d+\] = \{(.*?)\};" src)
                   second
                   (re-seq #"0x([0-9a-fA-F]+)UL")
                   (mapv #(Long/parseUnsignedLong (second %) 16)))
        nbits (parse-long (field "nbits"))
        fam {:name family
             :nbits nbits
             :codes codes
             :bit-x (coords "x")
             :bit-y (coords "y")
             :width-at-border (parse-long (field "width_at_border"))
             :total-width (parse-long (field "total_width"))
             :reversed-border (= "true" (field "reversed_border"))}]
    (when-not (= nbits (count (:bit-x fam)) (count (:bit-y fam)))
      (die "inconsistent bit layout in " file))
    (when (empty? codes) (die "no codes found in " file))
    fam))

;; Returns a total-width x total-width vector of rows; true = white.
(defn render-tag [{:keys [codes nbits bit-x bit-y width-at-border total-width reversed-border]} id]
  (let [code (nth codes id)
        white-border-width (+ width-at-border (if reversed-border 0 2))
        wbs (quot (- total-width white-border-width) 2)
        border-start (quot (- total-width width-at-border) 2)
        ring (for [i (range (dec white-border-width))
                   cell [[wbs (+ wbs i)]
                         [(+ wbs i) (- total-width 1 wbs)]
                         [(- total-width 1 wbs) (+ wbs i 1)]
                         [(+ wbs 1 i) wbs]]]
               cell)
        bits (for [i (range nbits)
                   :when (bit-test code (- nbits i 1))]
               [(+ (nth bit-y i) border-start) (+ (nth bit-x i) border-start)])
        white (set (concat ring bits))]
    (vec (for [y (range total-width)]
           (vec (for [x (range total-width)] (contains? white [y x])))))))

;; ---------------------------------------------------------------------------
;; SVG layout (millimetres)

(defn parse-ids [spec max-id]
  (let [ids (->> (str/split spec #",")
                 (map str/trim)
                 (remove str/blank?)
                 (mapcat (fn [part]
                           (if-let [[_ a b] (re-matches #"(\d+)-(\d+)" part)]
                             (range (parse-long a) (inc (parse-long b)))
                             [(or (parse-long part) (die "invalid id '" part "'"))])))
                 distinct
                 vec)]
    (when (empty? ids) (die "no ids given"))
    (doseq [id ids]
      (when-not (< -1 id (inc max-id)) (die "id " id " out of range 0.." max-id)))
    ids))

(defn fmt [x] (format "%.3f" (double x)))

(defn tag-svg [grid x y cell]
  ;; Black cells merged into horizontal runs.
  (str/join
   (for [[row-index row] (map-indexed vector grid)
         [start len] (loop [x 0 runs []]
                       (if (>= x (count row))
                         runs
                         (if (row x)
                           (recur (inc x) runs)
                           (let [end (or (first (filter #(row %) (range x (count row)))) (count row))]
                             (recur end (conj runs [x (- end x)]))))))]
     (format "<rect x=\"%s\" y=\"%s\" width=\"%s\" height=\"%s\"/>"
             (fmt (+ x (* start cell))) (fmt (+ y (* row-index cell)))
             (fmt (+ (* len cell) 0.01)) (fmt (+ cell 0.01))))))

(defn page-svg [fam items {:keys [size site]} cell page-no pages]
  (let [body
        (str/join
         (for [{:keys [id x y box quiet]} items]
           (let [tag-w (* cell (:total-width fam))
                 label (str (:name fam) "  #" id "  ·  " (format "%.1f" (double size)) " mm"
                            (when-not (str/blank? site) (str "  ·  " site)))]
             (str
              ;; Cutting guide around the quiet zone.
              (format "<rect x=\"%s\" y=\"%s\" width=\"%s\" height=\"%s\" fill=\"none\" stroke=\"#b0b0b0\" stroke-width=\"0.2\" stroke-dasharray=\"1.5 1.5\"/>"
                      (fmt x) (fmt y) (fmt box) (fmt (+ box 7)))
              "<g fill=\"#000\" shape-rendering=\"crispEdges\">" (tag-svg (render-tag fam id) (+ x quiet) (+ y quiet) cell) "</g>"
              (format "<text x=\"%s\" y=\"%s\" font-family=\"sans-serif\" font-size=\"3.2\" text-anchor=\"middle\" fill=\"#333\">%s</text>"
                      (fmt (+ x (/ box 2))) (fmt (+ y box 4.5)) label)
              (str "<!-- tag width incl. white border: " (fmt tag-w) " mm -->")))))
        footer-y (- page-h 8)]
    (str "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         (format "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%smm\" height=\"%smm\" viewBox=\"0 0 %s %s\">"
                 (fmt page-w) (fmt page-h) (fmt page-w) (fmt page-h))
         "<rect width=\"100%\" height=\"100%\" fill=\"#fff\"/>"
         body
         ;; 100 mm scale bar to verify that the printer did not rescale.
         (format "<g><rect x=\"12\" y=\"%s\" width=\"100\" height=\"1.2\" fill=\"#000\"/>" (fmt (- footer-y 3)))
         (format "<rect x=\"12\" y=\"%s\" width=\"0.3\" height=\"3\" fill=\"#000\"/>" (fmt (- footer-y 4)))
         (format "<rect x=\"111.7\" y=\"%s\" width=\"0.3\" height=\"3\" fill=\"#000\"/></g>" (fmt (- footer-y 4)))
         (format "<text x=\"12\" y=\"%s\" font-family=\"sans-serif\" font-size=\"2.6\" fill=\"#333\">%s</text>"
                 (fmt (+ footer-y 1.5))
                 (str "This bar must measure 100 mm. Print at 100 % / actual size on matte paper.  "
                      "BeastTagXR  ·  page " page-no "/" pages))
         "</svg>\n")))

(defn layout [fam ids {:keys [size margin]}]
  (let [cell (/ size (:width-at-border fam))
        quiet cell                                    ; extra white margin outside the tag
        box (+ (* cell (:total-width fam)) (* 2 quiet))
        label-h 7.0
        gap 4.0
        usable-w (- page-w (* 2 margin))
        usable-h (- page-h (* 2 margin) 10)           ; footer
        cols (int (Math/floor (/ (+ usable-w gap) (+ box gap))))
        rows (int (Math/floor (/ (+ usable-h gap) (+ box label-h gap))))]
    (when (or (< cols 1) (< rows 1))
      (die "a " size " mm tag does not fit on A4 with " margin " mm margins"))
    (let [per-page (* cols rows)
          x0 (+ margin (/ (- usable-w (- (* cols (+ box gap)) gap)) 2))]
      {:cell cell
       :pages (vec (for [page (partition-all per-page ids)]
                     (vec (map-indexed
                           (fn [i id]
                             {:id id :box box :quiet quiet
                              :x (+ x0 (* (mod i cols) (+ box gap)))
                              :y (+ margin (* (quot i cols) (+ box label-h gap)))})
                           page))))})))

;; ---------------------------------------------------------------------------

(defn -main [args]
  (let [opts (cli/parse-opts args {:spec cli-spec})]
    (when (:help opts)
      (println "Usage: scripts/make-tag-sheet.bb [options]\n")
      (println (cli/format-opts {:spec cli-spec}))
      (System/exit 0))
    (when-not (fs/which "rsvg-convert")
      (die "rsvg-convert not found (emerge gnome-base/librsvg)"))
    (let [fam (parse-family (find-source-dir (:source opts)) (:family opts))
          ids (parse-ids (:ids opts) (dec (count (:codes fam))))
          {:keys [cell pages]} (layout fam ids opts)
          output (str (fs/absolutize (:output opts)))
          tmp (str (fs/create-temp-dir {:prefix "tag-sheet"}))
          svgs (vec (for [[i items] (map-indexed vector pages)]
                      (let [f (str (fs/path tmp (format "page-%02d.svg" (inc i))))]
                        (spit f (page-svg fam items opts cell (inc i) (count pages)))
                        f)))]
      (apply p/shell "rsvg-convert" "--format=pdf" "--output" output svgs)
      (if (:keep-svg opts)
        (doseq [f svgs]
          (fs/copy f (fs/path (fs/parent output) (str (fs/strip-ext (fs/file-name output)) "-" (fs/file-name f)))
                   {:replace-existing true}))
        nil)
      (fs/delete-tree tmp)
      (println (format "Wrote %s: %d %s tag(s), %.1f mm, %d page(s)"
                       output (count ids) (:name fam) (double (:size opts)) (count pages))))))

(-main *command-line-args*)
