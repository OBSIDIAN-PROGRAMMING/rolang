" Vim syntax file for RoLang
" Language: RoLang (mix of C, Rust and Go syntax)
" Maintainer: RoLang contributors
if exists("b:current_syntax")
  finish
endif

" Function definition name: build-> name(...) / stack->main(...)
" (defined first: at the same start position, the first item defined wins)
syn match roFunctionName "\(build-> \)\@<=[A-Za-z_][A-Za-z0-9_]*"
syn match roFunctionName "\(build->\)\@<=[A-Za-z_][A-Za-z0-9_]*"
syn match roFunctionName "\(stack->\)\@<=[A-Za-z_][A-Za-z0-9_]*"

" Class names: in class/build->class headers, and Capitalized type/constructor names
syn match roClassName "\(class \)\@<=[A-Za-z_][A-Za-z0-9_]*"
syn match roClassName "\(build->class \)\@<=[A-Za-z_][A-Za-z0-9_]*"
syn match roClassName "\(enum \)\@<=[A-Za-z_][A-Za-z0-9_]*"
syn match roClassName "\(interface \)\@<=[A-Za-z_][A-Za-z0-9_]*"
syn match roEnumVariant "\<[A-Z][A-Za-z0-9_]*::[A-Za-z_][A-Za-z0-9_]*"
syn match roClassName "\<[A-Z][A-Za-z0-9_]*"

" Keywords: RoLang build->/stack->/class/build->class, Rust let/mut, Go defer, shared if/else/while/for/in
syn keyword roKeyword let mut build stack class pub enum consultate interface super return if else while for in break continue defer const match go
syn match roKeyword "build->class"
" CLI / GUI blocks (English-like syntax)
syn keyword roKeyword cli command flag option argument window label button entry checkbox close about as default checked
" Booleans
syn keyword roBoolean true false
" Types (all three parent languages' spellings)
syn keyword roType i8 i16 i32 i64 u8 u16 u32 u64 isize usize f32 f64 bool string str char void int float response json map

" Imports: builtin names, and module paths (rolang::import::<./path>)
syn match roImport "rolang::\(import\|mod\)::<[a-zA-Z0-9_./-]*\ze>"
syn keyword roKeyword pin led pwm analog touch hall serial i2c spi wifi bluetooth simulate camera display watchdog deep sleep restart setup loop every uart gpio adc dac
syn keyword roKeyword connect accept send receive timeout probe scan ask spawn udp
syn keyword roKeyword flipper subghz rfid nfc mifare infrared ibutton badusb listen analyze record replay emulate scan capture inject terminal ssh wireguard openvpn ikev2 hotspot nvme sdr cellular satellite kodi plex
syn keyword roKeyword request netty
" ex_lang brace paths: {./file.py}, {/abs/path}, {script.sh}
syn match roBracePath "{[A-Za-z0-9_./-]\+}"
syn match roImport "rolang::import::<\.\.\?/[a-zA-Z0-9_./-]*\ze>"
" prt_ / prt / eprt_ / eprt printing builtins (called like prt_("..."))
syn match roQuickprt "\<\(say\|print\|println\|eprt_\|prt_\|eprt\|prt\)\ze\s*("
syn match roQuickprt "\<\(say\|print\|println\|eprt_\|prt_\|eprt\|prt\)\ze?"
" errors import: eprt_<kind> error printing, and the fatal '?' form
syn match roErrorPrint "\<eprt_[a-z][a-z0-9_]*\ze\s*("
syn match roErrorPrint "\<eprt_[a-z][a-z0-9_]*\ze?"
syn match roErrorMark "?"
" catch_error import markers: catch_error(main); ... end_catch(main);
syn match roCatchMarker "\<\(catch_error\|end_catch\)\ze\s*("
" colorgirl mod: color_*/style_* ANSI variables
syn match roColorVar "\<\(color\|style\)_[a-z_]*"
" nmap import: map_string{...} command maps
syn match roIoBuiltin "\<map_string\ze\s*{"
" io builtins and Result constructors
syn match roIoBuiltin "\<\(readln\|read_file\|write_file\|file_exists\|parse_i64\|parse_f64\|chr\|ord\|name_and_start_wifi\|name_and_start_blues\|start_wifi_hotspot\|stop_wifi_hotspot\|wifi_hotspot_active\|set_bluetooth_discoverable\|bluetooth_name\|regex_match\|regex_find\|regex_groups\|compressed\|decompressed\|http_get\|http_post\|http_status\|request_get\|request_post\|request_put\|request_patch\|request_delete\|request_head\|request_send\|make_session\|session_header\|session_timeout\|session_get\|session_post\|session_put\|session_patch\|session_delete\|session_head\|session_send\|network_interfaces\|all_interfaces\|interface_addresses\|interface_mac\|interface_up\|parse_ipv4\|ip_version\|is_ip\|ip_is_private\|ip_to_int\|int_to_ip\|cidr_network\|cidr_broadcast\|cidr_prefix\|cidr_count\|in_subnet\|reverse_name\|can_connect\|port_open\|local_ip\|capture_packets\|capture_bytes\|capture_duration\|capture_protocols\|default_gateway\|connections\|bytes_sent\|bytes_received\|is_loopback\|is_multicast\|hostmask\|hex_of\|text_of\|packet_summary\|packet_field\|craft_udp\|craft_icmp\|packets_of_capture\|analyze_capture\|nmap_scan\|banner_grab\|scan_parallel\|make_uuid\|sprint\|sqrt\|pow\|floor\|ceil\|abs\|min\|max\|make_map\|map_put\|map_get_or\|map_get\|map_has\|map_delete\|map_len\|map_keys\|hostname\|ex_cmd\|ex_cmd_\|ex_lang\|set_client\|set_server\|create_file\|open_file\|write_file_newline\|close_file\|read_text\|list_files\|open_database\|close_database\|create_backend\|on_get\|on_post\|on_put\|on_delete\|on_patch\|on_route\|on_not_found\|listen_on\|serve_requests\|allow_any_origin\|log_requests\|require_api_key\|limit_requests\|limit_body\|add_health_check\|serve_files\|request_method\|request_path\|request_param\|request_query_or\|request_query\|request_header\|request_body\|request_ip\|reply_text\|reply_json\|reply_error\|reply_status\|reply_header\|reply_redirect\|backend_get\|backend_post\|backend_status\|start_coding\|end_code\|build_web_page\|crypto_sha256\|crypto_sha512\|crypto_md5\|crypto_sha1\|crypto_hmac_sha256\|crypto_encrypt\|crypto_decrypt\|crypto_generate_key\|crypto_random_bytes\|crypto_random_token\|crypto_password_hash\|crypto_password_verify\|base64_encode\|base64_decode\|hex_encode\|hex_decode\|random_int\|random_float\|random_uuid\|uuid_v4\|path_join\|path_base\|path_dir\|path_ext\|env_get\|env_set\|os_cwd\|os_platform\|log_info\|log_warn\|log_error\|url_encode\|url_decode\|now_iso\|datetime_now\|timestamp_ms\|datetime_ts\|process_run\|process_exit\|assert_true\|assert_eq\|csv_parse_line\|csv_join\|bytes_len\)\ze\s*("
syn match roIoBuiltin "\<ok\ze\s*("
syn match roResultCtor "\<err_[a-z][a-z0-9_]*\ze\s*("
" method calls: obj.method(...), xs.push(...), xs.len(), r.unwrap()
syn match roMethodCall "\(\.\)\@<=[A-Za-z_][A-Za-z0-9_]*\ze\s*("
" Numbers (decimal, hex, floats, underscores like 1_000)
syn match roNumber "\<0[xX][0-9a-fA-F_]\+\>"
syn match roNumber "\<[0-9][0-9_]*\>"
syn match roFloat "\<[0-9][0-9_]*\.[0-9][0-9_]*\([eE][+-]\?[0-9]\+\)\?\>"

" Strings, with the {} format placeholders inside highlighted
syn match roEscape contained "\\."
syn match roPlaceholder contained "{[^{}]*}" "{{" "}}"
syn region roString start=+"+ skip=+\\"+ end=+"+ contains=roEscape,roPlaceholder

" Character literals
syn match roChar "'\\.'\|'[^'\\]'"

" Comments
syn match roComment "//.*$"
syn region roCommentBlock start="/\*" end="\*/"

" Operators, including RoLang's :=, .., ..=, -> and ::
syn match roOperator ":=\|->\|::\|+=\|-=\|\*=\|/=\|%=\|==\|!=\|<=\|>=\|&&\|&=\|<<\|>>\|&"
syn match roOperator "\^=\|\^\|\~"
syn match roOperator "||"
syn match roLambdaBar "|"          " closure parameter bars: |x: i64|
syn match roOperator "++\|--"
syn match roRange "\.\.\=\|\.\."

hi def link roKeyword     Keyword
hi def link roBoolean     Boolean
hi def link roType        Type
hi def link roImport      PreProc
hi def link roBracePath   String
hi def link roQuickprt    Function
hi def link roErrorPrint  ErrorMsg
hi def link roErrorMark   ErrorMsg
hi def link roCatchMarker ErrorMsg
hi def link roColorVar    Function
hi def link roMethodCall  Function
hi def link roIoBuiltin   Function
hi def link roResultCtor  ErrorMsg
hi def link roFunctionName Function
hi def link roClassName   Type
hi def link roEnumVariant Type
hi def link roNumber      Number
hi def link roFloat       Float
hi def link roString      String
hi def link roEscape      SpecialChar
hi def link roPlaceholder SpecialChar
hi def link roChar        Character
hi def link roComment     Comment
hi def link roCommentBlock Comment
hi def link roOperator    Operator
hi def link roLambdaBar   Operator
hi def link roRange       Operator

let b:current_syntax = "rolang"
