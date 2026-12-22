[
  "let"
  "mut"
  "pub"
  "build->"
  "stack->"
  "class"
  "enum"
  "interface"
  "consultate::"
  "return"
  "if"
  "else"
  "while"
  "for"
  "in"
  "break"
  "continue"
  "defer"
  "const"
  "match"
  "go"
  "super"
  "cli"
  "command"
  "flag"
  "option"
  "argument"
  "window"
  "label"
  "button"
  "entry"
  "checkbox"
  "set_client"
  "set_server"
  "udp"
  "connect"
  "send"
  "receive"
  "timeout"
  "probe"
  "scan"
  "spawn"
  "esp32"
  "arduino"
  "raspberrypi"
  "setup"
  "loop"
  "camera"
  "display"
  "pin"
  "led"
  "pwm"
  "wait"
  "sleep"
  "deep"
  "restart"
  "watchdog"
  "serial"
  "i2c"
  "spi"
  "wifi"
  "bluetooth"
  "simulate"
  "every"
  "times"
  "create_file"
  "open_file"
  "write_file"
  "write_file_newline"
  "close_file"
  "read_text"
  "list_files"
  "file_exists"
  "file_size"
  "current_folder"
  "change_folder"
  "make_folder"
  "remove_folder"
  "copy_file"
  "move_file"
  "rename_file"
  "delete_file"
  "ask"
  "stream"
  "embed"
  "similarity"
  "model"
  "forget"
  "status"
  "exit"
  "arguments"
  "argument"
  "platform"
  "machine"
  "node"
  "kernel"
  "processor"
  "process"
  "parent"
  "home"
  "working"
  "environment"
  "run"
  "sleep"
  "join"
  "absolute"
  "rolang"
  "program"
  "change"
  "walk"
  "hash"
  "start"
  "add"
  "hex"
  "digest"
  "copy"
  "derive"
  "now"
  "monotonic"
  "performance"
  "gather"
  "await"
  "cancel"
  "shared"
  "increase"
  "decrease"
  "signal"
  "acquire"
  "broadcast"
  "timezone"
  "observes"
  "format"
  "parse"
  "readable"
  "flipper"
  "listen"
  "analyze"
  "replay"
  "emulate"
  "scan"
  "capture"
  "inject"
  "start_coding"
  "end_code"
] @keyword

((identifier) @keyword
 (#match? @keyword "^(color_[a-z_]+|style_[a-z_]+|close|accept|hostname|name_and_start_wifi|name_and_start_blues|start_wifi_hotspot|stop_wifi_hotspot|wifi_hotspot_active|set_bluetooth_discoverable|bluetooth_name|create_password|regex_match|regex_find|regex_groups|compressed|decompressed|http_get|http_post|http_status|request_get|request_post|request_put|request_patch|request_delete|request_head|request_send|make_session|session_header|session_timeout|session_get|session_post|session_put|session_patch|session_delete|session_head|session_send|network_interfaces|all_interfaces|interface_addresses|interface_mac|interface_up|parse_ipv4|ip_version|is_ip|ip_is_private|ip_to_int|int_to_ip|cidr_network|cidr_broadcast|cidr_prefix|cidr_count|in_subnet|reverse_name|can_connect|port_open|local_ip|capture_packets|capture_bytes|capture_duration|capture_protocols|make_uuid|make_map|map_put|map_get|map_get_or|map_has|map_delete|map_len|map_keys|catch_error|end_catch|sprint|byte_len|byte_at|find_byte|byte_slice|counter|nanoseconds|barrier|queue|subghz|rfid|nfc|mifare|infrared|ibutton|badusb|terminal|ssh|wireguard|openvpn|ikev2|hotspot|nvme|sdr|cellular|satellite|kodi|plex|crypto_sha256|crypto_sha512|crypto_md5|crypto_sha1|crypto_hmac_sha256|crypto_encrypt|crypto_decrypt|crypto_generate_key|crypto_random_bytes|crypto_random_token|crypto_password_hash|crypto_password_verify|base64_encode|base64_decode|hex_encode|hex_decode|random_int|random_float|random_uuid|uuid_v4|path_join|path_base|path_dir|path_ext|env_get|env_set|os_cwd|os_platform|log_info|log_warn|log_error|url_encode|url_decode|now_iso|datetime_now|timestamp_ms|datetime_ts|process_run|process_exit|assert_true|assert_eq|csv_parse_line|csv_join|bytes_len)$"))

[
  "rolang::import::<"
  "rolang::mod::<"
  ">"
] @keyword.import

(import_target) @string.special

(string_literal) @string
(char_literal) @character
(number_literal) @number
(float_literal) @number.float
(bool_literal) @boolean
(comment) @comment

(identifier_type) @type

(function_definition
  name: (identifier) @function)

(method_definition
  name: (identifier) @function.method)

(class_definition
  name: (identifier) @type.class)

(enum_definition
  name: (identifier) @type.enum)

(interface_definition
  name: (identifier) @type.interface)

(field_definition
  name: (identifier) @property)

(variant
  name: (identifier) @constant)

(parameter
  name: (identifier) @variable.parameter)

(lambda_parameter
  name: (identifier) @variable.parameter)

(enum_value
  variant: (identifier) @constant)

(color_mod_expression
  color: (identifier) @constant
  mod: (identifier) @keyword)

(colorgirl_def_statement
  name: (identifier) @variable
  mod: (identifier) @keyword)

(postfix_expression
  method: (identifier) @function.method)

(postfix_expression
  field: (identifier) @property)

[
  "=="
  "!="
  "<="
  ">="
  "&&"
  "||"
  ":="
  "->"
  "=>"
  ".."
  "..="
  "+="
  "-="
  "*="
  "/="
  "%="
  "++"
  "&"
  "|"
  "^"
  "~"
  "<<"
  ">>"
  "&="
  "|="
  "^="
  "--"
] @operator
