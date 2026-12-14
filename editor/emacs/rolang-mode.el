;;; rolang-mode.el --- Major mode for RoLang (.ro) files -*- lexical-binding: t -*-

;; A small major mode for editing RoLang source files: keywords,
;; types, and builtins highlighted; // and /* */ comments; strings
;; and chars. Install by loading this file from your init:
;;
;;   (load "<path-to>/rolang-mode.el")
;;
;; or copy it into your Emacs load path and (require 'rolang-mode).

;;; Code:

(defvar rolang-mode-hook nil)

(defvar rolang-font-lock-keywords
  (list
   ;; Comments are handled by font-lock-comment faces via syntax table.
   ;; Keywords.
   (cons
    (regexp-opt
     '("let" "mut" "const" "pub" "build" "stack" "class" "enum"
       "interface" "consultate" "super" "return" "if" "else" "while"
       "for" "in" "break" "continue" "defer" "match" "true" "false"
       "defer")
     'words)
    font-lock-keyword-face)
   ;; Types.
   (cons
    (regexp-opt
     '("i8" "i16" "i32" "i64" "u8" "u16" "u32" "u64" "isize" "usize"
       "int" "f32" "f64" "float" "bool" "string" "str" "char" "void"
       "unit" "code" "Result" "response" "json" "map")
     'words)
    font-lock-type-face)
   ;; Builtins and mod words (highlighted when followed by a call).
   (cons
    (regexp-opt
     '("prt_" "prt" "eprt_" "eprt" "sprint" "start_coding" "end_code"
       "build_web_page" "readln" "read_file" "write_file" "file_exists"
       "parse_i64" "parse_f64" "chr" "ord"
       "request_get" "request_post" "request_put" "request_patch"
       "request_delete" "request_head" "request_send" "make_session"
       "session_header" "session_timeout" "session_get" "session_post"
       "session_put" "session_patch" "session_delete" "session_head"
       "session_send" "http_get" "http_post" "http_status"
       "network_interfaces" "all_interfaces" "interface_addresses" "interface_mac"
       "interface_up" "parse_ipv4" "ip_version" "is_ip" "ip_is_private" "ip_to_int"
       "int_to_ip" "cidr_network" "cidr_broadcast" "cidr_prefix" "cidr_count"
       "in_subnet" "resolve" "reverse_name" "can_connect" "port_open" "local_ip"
       "capture_packets" "capture_bytes" "capture_duration" "capture_protocols"
       "default_gateway" "connections" "bytes_sent" "bytes_received"
       "is_loopback" "is_multicast" "hostmask" "hex_of" "text_of"
       "packet_summary" "packet_field" "craft_udp" "craft_icmp"
       "packets_of_capture" "analyze_capture" "nmap_scan" "banner_grab"
       "scan_parallel")
     'words)
    font-lock-builtin-face))
  "Font-lock keywords for `rolang-mode'.")

(defvar rolang-mode-syntax-table
  (let ((table (make-syntax-table)))
    ;; / starts a comment with // and /* */.
    (modify-syntax-entry ?/ ". 124b" table)
    (modify-syntax-entry ?* ". 23b" table)
    (modify-syntax-entry ?\n "> b" table)
    ;; Strings and char literals.
    (modify-syntax-entry ?\" "\"" table)
    (modify-syntax-entry ?\' "\"" table)
    table)
  "Syntax table for `rolang-mode'.")

(define-derived-mode rolang-mode prog-mode "RoLang"
  "Major mode for editing RoLang source files."
  :syntax-table rolang-mode-syntax-table
  (setq-local font-lock-defaults '(rolang-font-lock-keywords))
  (setq-local comment-start "// ")
  (setq-local comment-end "")
  (setq-local comment-start-skip "//+\\s-*")
  (setq-local indent-line-function #'indent-relative-first-indentation-point))

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.\\(ro\\|rolang\\|rol\\)\\'" . rolang-mode))

(provide 'rolang-mode)
;;; rolang-mode.el ends here
