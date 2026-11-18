#!/usr/bin/env bb
;; Install the VITURE glasses SDK (libglasses) into a local prefix (D-096).
;;
;; The SDK is proprietary and not packaged in Gentoo, so it is never committed
;; to this repository. This script extracts only the public headers and
;; libglasses.so from the official "VITURE XR Glasses SDK for Linux x86_64"
;; zip and writes a viture-glasses.pc file, so Meson finds the library through
;; pkg-config like every other dependency. The bundled OpenCV 4.2, libusb and
;; libcarina_vio are skipped: they are only needed for Carina (Luma Ultra)
;; tracking, and would shadow system libraries.

(ns install-viture-sdk
  (:require [babashka.cli :as cli]
            [babashka.fs :as fs]
            [clojure.java.io :as io]
            [clojure.string :as str])
  (:import [java.util.zip ZipFile]))

(def cli-spec
  {:zip    {:require true :desc "Path to VITURE_XR_Glasses_SDK_for_Linux_x86_64.zip"}
   :prefix {:default (str (fs/path (fs/home) ".local" "opt" "viture-sdk"))
            :desc "Installation prefix"}
   :help   {:coerce :boolean :alias :h :desc "Show help"}})

(def header-re #"include/(viture_[a-z_]+\.h)")
(def library-entry "x86_64/libglasses.so")

(defn fail [& parts]
  (binding [*out* *err*] (println (str "install-viture-sdk: " (str/join " " parts))))
  (System/exit 1))

(defn copy-entry [^ZipFile zip entry target]
  (fs/create-dirs (fs/parent target))
  (with-open [in (.getInputStream zip entry)]
    (io/copy in (fs/file target)))
  (str target))

(defn sdk-version [header-text]
  (let [part (fn [name]
               (or (second (re-find (re-pattern (str "#define VITURE_VERSION_" name "\\s+(\\d+)"))
                                    header-text))
                   (fail "cannot read VITURE_VERSION_" name "from viture_version.h")))]
    (str/join "." (map part ["MAJOR" "MINOR" "PATCH"]))))

(defn pc-file [prefix version]
  (str "prefix=" prefix "\n"
       "includedir=${prefix}/include/viture\n"
       "libdir=${prefix}/lib\n"
       "\n"
       "Name: viture-glasses\n"
       "Description: VITURE XR glasses SDK (libglasses), proprietary binary\n"
       "Version: " version "\n"
       "Cflags: -I${includedir}\n"
       ;; The library has no versioned SONAME and lives outside the loader
       ;; path, so binaries carry an rpath to it.
       "Libs: -L${libdir} -Wl,-rpath,${libdir} -lglasses\n"))

(defn install! [{:keys [zip prefix]}]
  (when-not (fs/regular-file? zip) (fail "no such file:" zip))
  (let [prefix (str (fs/absolutize prefix))
        include-dir (fs/path prefix "include" "viture")
        lib-dir (fs/path prefix "lib")]
    (with-open [z (ZipFile. (str zip))]
      (let [entries (enumeration-seq (.entries z))
            headers (keep (fn [e] (when-let [[_ name] (re-matches header-re (.getName e))]
                                    [e name]))
                          entries)
            library (.getEntry z library-entry)]
        (when (empty? headers) (fail "no include/viture_*.h in" zip))
        (when-not library (fail "no" library-entry "in" zip))
        (doseq [[e name] headers]
          (copy-entry z e (fs/path include-dir name)))
        (let [lib (copy-entry z library (fs/path lib-dir "libglasses.so"))]
          (fs/set-posix-file-permissions lib "rwxr-xr-x"))
        (let [version (sdk-version (slurp (fs/file include-dir "viture_version.h")))
              pc-path (fs/path lib-dir "pkgconfig" "viture-glasses.pc")]
          (fs/create-dirs (fs/parent pc-path))
          (spit (fs/file pc-path) (pc-file prefix version))
          (println (str "Installed VITURE SDK " version " (" (count headers) " headers) into " prefix))
          (println)
          (println "Configure the build with:")
          (println (str "  meson setup build --pkg-config-path=" (fs/parent pc-path) " -Dviture_sdk=enabled"))
          (println "or, for an existing build directory:")
          (println (str "  meson configure build --pkg-config-path=" (fs/parent pc-path) " -Dviture_sdk=enabled")))))))

(let [opts (cli/parse-opts *command-line-args*
                           {:spec cli-spec
                            :error-fn (fn [{:keys [msg]}]
                                        (println msg)
                                        (println (cli/format-opts {:spec cli-spec}))
                                        (System/exit 2))})]
  (if (:help opts)
    (println (cli/format-opts {:spec cli-spec}))
    (install! opts)))
