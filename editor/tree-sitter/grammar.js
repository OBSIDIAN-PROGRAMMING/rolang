// Tree-sitter grammar for RoLang 1.0.
// Covers the full syntax in SPEC.md: functions (build->/stack->), classes
// and build->class, inheritance/interfaces, enums + consultate, closures,
// generics, imports, and the errors/io builtins (as plain calls).
// Regenerate with: tree-sitter generate (in this directory).

module.exports = grammar({
  name: "rolang",

  extras: $ => [
    /\s/,
    $.comment,
    $.preprocessor_line,
  ],

  externals: $ => [
    $.code_block_content,
  ],

  word: $ => $.identifier,

  conflicts: $ => [
    [$.block],
    [$.class_definition],
    [$.build_class_block],
    [$.enum_definition],
    [$.interface_definition],
    [$.cli_statement],
    [$.cli_command],
    [$.gui_statement],
    [$.socket_statement],
    [$.esp32_statement],
    [$.flipper_statement],
    [$.match_statement],
    [$.consultate_statement],
    [$.for_statement],
    [$.expression],
    [$.primary_expression, $.enum_value],
    [$.primary_expression, $.postfix_expression],
    [$.lambda_literal],
    [$.import_statement],
    [$.for_statement, $.expression_statement],
    [$.for_statement, $.let_statement, $.assign_statement, $.incdec_statement, $.expression_statement],
    [$.let_statement, $.expression_statement],
    [$.assign_statement, $.expression_statement],
    [$.enum_value],
    [$.enum_value, $.postfix_expression],
    [$.consultate_pattern],
    [$.lambda_parameter],
    [$.identifier_type, $.primary_expression],
    [$.named_type, $.primary_expression],
    [$.type, $.expression],
    [$.identifier_type, $.primary_expression, $.enum_value],
    [$.named_type, $.primary_expression, $.enum_value],
    [$.postfix_expression, $.primary_expression, $.enum_value],
    [$.unary_expression, $.brace_path],
    [$.esp_op, $.expression_statement],
    [$.fs_op, $.expression_statement],
    [$.ai_op, $.expression_statement],
    [$.sql_op, $.expression_statement],
    [$.sql_select, $.expression_statement],
    [$.sys_op, $.expression_statement],
    [$.ai_op, $.esp_op, $.fs_op, $.sql_op, $.sys_op, $.hash_op],
    [$.json_op, $.expression_statement],
    [$.conc_op, $.expression_statement],
    [$.time_op, $.expression_statement],
    [$.json_op, $.conc_op, $.time_op, $.flipper_op, $.expression_statement],
    [$.conc_op, $.esp_op],
    [$.conc_op, $.sleep_op],
    [$.json_op, $.esp_op],
    [$.time_op, $.esp_op],
    [$.json_op, $.sql_op],
    [$.conc_op, $.sql_op],
    [$.time_op, $.sys_op],
    [$.conc_op, $.sys_op],
    [$.time_op, $.conc_op],
    [$.json_op, $.fs_op],
    [$.conc_op, $.fs_op],
    [$.json_op, $.conc_op],
    [$.flipper_op, $.expression_statement],
    [$.flipper_op, $.esp_op],
    [$.flipper_op, $.socket_send],
    [$.flipper_op, $.primary_expression],
    [$.flipper_op, $.postfix_expression],
    [$.flipper_op, $.json_op],
    [$.flipper_op, $.sleep_op],
    [$.flipper_op, $.conc_op],
    [$.flipper_op, $.time_op],
    [$.flipper_op, $.sys_op],
    [$.flipper_op, $.sql_op],
    [$.flipper_op, $.fs_op],
    [$.flipper_op, $.ai_op],
    [$.flipper_op, $.json_op, $.sleep_op],
    [$.flipper_op, $.json_op, $.esp_op],
    [$.esp_op, $.json_op, $.conc_op, $.flipper_op],
    [$.esp_op, $.json_op, $.conc_op],
    [$.sys_op, $.conc_op, $.flipper_op],
    [$.hash_op, $.flipper_op],
    [$.json_op, $.time_op],
    [$.code_block, $.empty_statement],
    [$.code_block],
    [$.esp_op, $.sql_op],
    [$.esp_op, $.ai_op],
    [$.fs_op, $.ai_op],
    [$.fs_op, $.postfix_expression],
    [$.fs_op, $.primary_expression],
    [$.esp_every, $.expression_statement],
    [$.socket_send, $.expression_statement],
    [$.socket_statement],
    [$.ai_op, $.parenthesized_expression],
    [$.socket_probe, $.expression_statement],
    [$.socket_scan, $.expression_statement],
    [$.socket_statement, $.parenthesized_expression],
    [$.socket_scan, $.flipper_op],
    [$.go_statement, $.expression_statement],
    [$.colorgirl_def_statement, $.color_mod_expression],
    [$.colorgirl_def_statement, $.assign_statement],
    [$.data_op, $.conc_op],
    [$.data_op, $.hash_op],
    [$.data_op, $.sys_op],
    [$.data_op, $.sql_op],
    [$.data_op, $.flipper_op],
    [$.hash_op, $.data_op, $.flipper_op],
    [$.conc_op, $.data_op, $.flipper_op],
  ],

  rules: {
    program: $ => repeat(choice(
      $.import_statement,
      $.function_definition,
      $.class_definition,
      $.build_class_block,
      $.enum_definition,
      $.interface_definition,
      $.statement,
    )),

    comment: $ => token(choice(
      seq('//', /.*/),
      seq('/*', /[^*]*\*+([^/*][^*]*\*+)*/, '/'),
    )),

    // ---- imports -----------------------------------------------------
    import_statement: $ => seq(
      choice('rolang::import::<', 'rolang::mod::<'),
      $.import_target,
      '>',
      optional(';'),
    ),
    import_target: $ => choice(
      'quickprt', 'errors', 'io', 'request', 'netty',
      token(prec(1, /[A-Za-z0-9_.\/-]+/)),
    ),

    // ---- declarations ------------------------------------------------
    function_definition: $ => seq(
      optional('pub'),
      choice('build->', 'stack->'),
      field('name', $.identifier),
      optional($.type_parameters),
      '(',
      optional(commaSep($.parameter)),
      ')',
      optional(seq('->', field('return_type', $.type))),
      field('body', $.block),
    ),

    method_definition: $ => seq(
      optional('pub'),
      'build->',
      field('name', $.identifier),
      optional($.type_parameters),
      '(',
      optional(commaSep(choice($.self_parameter, $.parameter))),
      ')',
      optional(seq('->', field('return_type', $.type))),
      field('body', $.block),
    ),

    parameter: $ => seq(
      optional('mut'),
      field('name', $.identifier),
      ':',
      field('type', $.type),
    ),

    self_parameter: $ => seq(
      optional('mut'),
      'self',
      optional(seq(':', $.type)),
    ),

    type_parameters: $ => seq(
      '<',
      commaSep(seq($.identifier, optional(seq(':', $.type)))),
      '>',
    ),

    class_definition: $ => seq(
      optional('pub'),
      'class',
      field('name', $.identifier),
      optional($.type_parameters),
      optional(seq(':', commaSep($.named_type))),
      '{',
      repeat(choice($.field_definition, $.comment)),
      '}',
      optional('}'),
    ),

    field_definition: $ => seq(
      optional('mut'),
      field('name', $.identifier),
      ':',
      field('type', $.type),
      ';',
    ),

    build_class_block: $ => seq(
      'build->',
      'class',
      field('name', $.identifier),
      '{',
      repeat($.method_definition),
      '}',
      optional('}'),
    ),

    enum_definition: $ => seq(
      optional('pub'),
      'enum',
      field('name', $.identifier),
      optional($.type_parameters),
      '{',
      commaSep($.variant),
      optional(','),
      '}',
      optional('}'),
    ),

    variant: $ => seq(
      field('name', $.identifier),
      optional(seq('(', commaSep($.type), ')')),
    ),

    interface_definition: $ => seq(
      optional('pub'),
      'interface',
      field('name', $.identifier),
      optional($.type_parameters),
      '{',
      repeat($.interface_method),
      '}',
      optional('}'),
    ),

    interface_method: $ => seq(
      optional('pub'),
      'build->',
      field('name', $.identifier),
      '(',
      optional(commaSep(choice($.self_parameter, $.parameter))),
      ')',
      optional(seq('->', field('return_type', $.type))),
      ';',
    ),

    // ---- types ---------------------------------------------------------
    type: $ => choice(
      $.function_type,
      $.array_type,
      $.result_type,
      $.named_type,
    ),

    function_type: $ => seq(
      '(',
      optional(commaSep($.type)),
      ')',
      '->',
      $.type,
    ),

    array_type: $ => seq('[', $.type, ']'),

    result_type: $ => seq(
      'Result',
      '[',
      $.type,
      ',',
      $.identifier,
      ']',
    ),

    named_type: $ => seq(
      $.identifier_type,
      optional(seq('<', commaSep($.type), '>')),
    ),

    identifier_type: $ => $.identifier,

    // ---- statements ----------------------------------------------------
    statement: $ => choice(
      $.block,
      $.let_statement,
      $.assign_statement,
      $.incdec_statement,
      $.if_statement,
      $.while_statement,
      $.for_statement,
      $.return_statement,
      $.break_statement,
      $.continue_statement,
      $.defer_statement,
      $.consultate_statement,
      $.const_statement,
      $.match_statement,
      $.go_statement,
      $.colorgirl_def_statement,
      $.cli_statement,
      $.gui_statement,
      $.socket_statement,
      $.socket_send,
      $.socket_receive,
      $.socket_timeout,
      $.socket_probe,
      $.socket_scan,
      $.esp32_statement,
      $.esp_every,
      $.esp_op,
      $.fs_op,
      $.ai_op,
      $.sql_op,
      $.sql_select,
      $.sys_op,
      $.hash_op,
      $.json_op,
      $.request_op,
      $.netty_op,
      $.conc_op,
      $.time_op,
      $.data_op,
      $.flipper_op,
      $.flipper_statement,
      $.code_block,
      $.end_code_statement,
      $.setup_statement,
      $.loop_statement,
      $.expression_statement,
      $.empty_statement,
    ),

    cli_statement: $ => seq(
      'cli',
      $.string_literal,
      optional(seq('about', $.string_literal)),
      '{',
      repeat($.cli_command),
      '}',
      optional('}'),
    ),

    cli_command: $ => seq(
      'command',
      $.string_literal,
      optional(seq('about', $.string_literal)),
      '{',
      repeat(choice($.cli_param, $.statement)),
      '}',
      optional('}'),
    ),

    cli_param: $ => seq(
      choice('flag', 'option', 'argument'),
      $.string_literal,
      optional(seq('about', $.string_literal)),
      optional(seq('default', $.string_literal)),
    ),

    gui_statement: $ => seq(
      'window',
      $.string_literal,
      optional(seq('about', $.string_literal)),
      '{',
      repeat($.gui_widget),
      '}',
      optional('}'),
    ),

    socket_statement: $ => seq(
      choice('set_client', 'set_server'),
      optional('('),
      $.expression,
      optional(')'),
      optional('udp'),
      '{',
      repeat($.statement),
      '}',
      optional('}'),
    ),

    socket_send: $ => seq(
      'send',
      $.expression,
      ';',
    ),

    socket_receive: $ => seq(
      'receive',
      'as',
      $.identifier,
      ';',
    ),

    socket_timeout: $ => seq(
      'timeout',
      $.expression,
      ';',
    ),

    socket_probe: $ => seq(
      'probe',
      choice(
        seq('as', $.identifier),
        seq($.expression, 'as', $.identifier),
      ),
      ';',
    ),

    socket_scan: $ => seq(
      'scan',
      choice($.string_literal, $.identifier),
      $.expression,
      choice('..', '..='),
      $.expression,
      'as',
      $.identifier,
      ';',
    ),

    setup_statement: $ => seq('setup', $.block),

    loop_statement: $ => seq('loop', $.block),

    esp32_statement: $ => seq(
      choice('esp32', 'arduino', 'raspberrypi'),
      '{',
      repeat($.statement),
      '}',
      optional('}'),
    ),

    esp_every: $ => seq(
      'every',
      $.expression,
      choice('seconds', 'milliseconds'),
      $.expression,
      'times',
      $.block,
    ),

    sleep_op: $ => prec(10, seq(
      'sleep',
      prec(10, repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '=', ',', '.', ':', '!', '&', '|',
                    '..', '->', '==', '!=', '<=', '>=', '&&', '||'))),
      ';',
    )),

    esp_op: $ => choice(
      seq(
      choice('pin', 'led', 'read', 'pwm', 'touch', 'release', 'wait',
             'deep', 'restart', 'watchdog', 'serial', 'i2c', 'spi',
             'wifi', 'bluetooth', 'simulate', 'camera', 'display'),
      prec(10, repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '=', ',', '.', ':', '!', '&', '|',
                    '..', '->', '==', '!=', '<=', '>=', '&&', '||'))),
      ';',
      ),
      seq('set', choice('pin', 'analog', 'dac', 'temperature', 'hall'), repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '=', ',', '.', ':', '!', '&', '|',
                    '..', '->', '==', '!=', '<=', '>=', '&&', '||')), ';'),
      prec(1, $.sleep_op),
    ),

    fs_op: $ => choice(
      seq(
        choice('create_file', 'open_file', 'write_file', 'write_file_newline',
               'read_text', 'list_files', 'file_exists', 'file_size',
               'change_folder', 'make_folder', 'remove_folder', 'delete_file'),
        '(',
        repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                      '(', ')', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->')),
        ')',
        optional(seq('as', $.identifier)),
        ';',
      ),
      seq(
        choice('copy_file', 'move_file', 'rename_file'),
        '(',
        repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                      '(', ')', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->')),
        ',',
        repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                      '(', ')', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->')),
        ')',
        ';',
      ),
      seq('close_file', optional(seq('(', ')')), ';'),
      seq('current_folder', 'as', $.identifier, ';'),
    ),

    ai_op: $ => choice(
      seq(
      choice('ask', 'stream', 'embed', 'similarity', 'model', 'status', 'forget'),
      repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',')),
      ';',
      ),
      seq('set', 'system', repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',')), ';'),
    ),

    sql_op: $ => seq(
      choice('open_database', 'close_database', 'create', 'table', 'insert', 'into',
             'values', 'update', 'delete', 'from', 'drop', 'execute', 'begin',
             'commit', 'rollback', 'transaction'),
      repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '.', ':', '<', '>', '!', '&', '|', '..', '->', ',', '=')),
      ';',
    ),

    sql_select: $ => seq(
      'select',
      repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '.', ':', '<', '>', '!', '&', '|', '..', '->', ',', '=')),
      $.block,
    ),

    sys_op: $ => choice(
      seq(
      choice('platform', 'machine', 'node', 'kernel', 'processor', 'process',
             'parent', 'home', 'working', 'environment', 'run',
             'is', 'file', 'join', 'folder', 'absolute', 'system', 'rolang',
             'program', 'change', 'walk', 'exit', 'arguments'),
      repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',', '=')),
      ';',
      ),
      seq('set', 'environment', repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',', '=')), ';'),
      seq('argument', 'count', repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',', '=')), ';'),
      $.sleep_op,
    ),

    preprocessor_line: $ => token(/#.*/),

    /* Body is foreign source: one opaque external token, scanned
     * brace/string/comment-aware (see src/scanner.c). */
    code_block: $ => seq(
      'start_coding',
      '(',
      $.string_literal,
      ')',
      '{',
      optional($.code_block_content),
      '}',
    ),

    end_code_statement: $ => seq('end_code', '(', ')', ';'),

    hash_op: $ => seq(
      choice('hash', 'start', 'add', 'hex', 'digest', 'copy', 'derive'),
      repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',', '=')),
      ';',
    ),

    json_op: $ => seq(
      choice('to', 'from', 'read', 'write'),
      repeat1(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '[', ']', '{', '}', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',', '=')),
      ';',
    ),

    request_op: $ => seq(
      'request',
      choice('get', 'post', 'put', 'patch', 'delete', 'head'),
      repeat1(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '[', ']', '{', '}', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',', '=')),
      ';',
    ),

    netty_op: $ => seq(
      'netty',
      repeat1(choice('in', $.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '[', ']', '{', '}', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',', '=')),
      ';',
    ),

    conc_op: $ => seq(
      choice('start', 'spawn', 'wait', 'result', 'await', 'gather', 'cancel', 'sleep', 'shared',
             'increase', 'decrease', 'set', 'read', 'make', 'lock', 'unlock', 'signal',
             'clear', 'acquire', 'release', 'put', 'take', 'size', 'worker', 'current',
             'is', 'run', 'broadcast'),
      repeat1(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '[', ']', '{', '}', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',', '=')),
      ';',
    ),

    time_op: $ => seq(
      choice('now', 'monotonic', 'performance', 'process', 'thread', 'format', 'parse',
             'readable', 'year', 'month', 'day', 'hour', 'minute', 'second', 'weekday',
             'yearday', 'daylight', 'utc', 'timezone', 'observes'),
      repeat1(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '[', ']', '{', '}', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|', '..', '->', ',', '=')),
      ';',
    ),

    data_op: $ => seq(
      choice('load', 'save', 'show', 'keep', 'sort', 'pick', 'summarize', 'average',
             'total', 'minimum', 'maximum', 'median', 'standard', 'quantile', 'count',
             'row', 'column', 'columns', 'numbers', 'value', 'correlation', 'describe',
             'first', 'head', 'remove', 'make', 'add', 'change', 'rename', 'drop',
             'bar', 'line', 'scatter', 'pie', 'histogram', 'box', 'heat', 'fit',
             'predict', 'teach', 'classify', 'clusters', 'data'),
      repeat1(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal,
                    '(', ')', '[', ']', '{', '}', '+', '-', '*', '/', '%', '.', ':', '!', '&', '|',
                    '..', '->', ',', '=', '==', '!=', '<', '>', '<=', '>=', '&&', '||', '?')),
      ';',
    ),

    flipper_statement: $ => seq(
      'flipper',
      optional('one'),
      '{',
      repeat($.statement),
      '}',
      optional('}'),
    ),

    flipper_op: $ => prec(3, seq(
      choice('listen', 'analyze', 'record', 'replay', 'create', 'test', 'emulate',
             'write', 'send', 'control', 'run', 'automate', 'scan', 'connect',
             'capture', 'inject', 'discover', 'detect', 'map', 'monitor',
             'configure', 'enable', 'add', 'segment', 'set', 'read', 'measure',
             'make', 'install', 'experiment', 'prototype', 'list', 'save',
             'delete', 'play', 'open', 'mount', 'load', 'transmission',
             'compile', 'ethernet', 'share'),
      repeat(choice($.identifier, $.string_literal, $.number_literal, $.float_literal, $.char_literal, '+=', '-=', '*=', '/=', '%=')),
      ';',
    )),

    json_literal: $ => seq('json', choice($.json_object, $.json_array)),

    map_string_literal: $ => prec(2, seq(
      'map_string',
      '{',
      commaSep($.expression),
      optional(','),
      '}',
    )),

    json_object: $ => seq(
      '{',
      commaSep(seq(choice($.string_literal, $.identifier), ':', $.expression)),
      optional(','),
      '}',
    ),

    json_array: $ => seq(
      '[',
      commaSep($.expression),
      optional(','),
      ']',
    ),

    gui_widget: $ => choice(
      seq(
        'label',
        $.string_literal,
        optional(seq('as', $.identifier)),
      ),
      seq(
        'entry',
        $.string_literal,
        'as',
        $.identifier,
        optional(seq('default', $.string_literal)),
      ),
      seq(
        'checkbox',
        $.string_literal,
        'as',
        $.identifier,
        optional('checked'),
      ),
      seq(
        'button',
        $.string_literal,
        $.block,
      ),
    ),

    block: $ => seq(
      '{',
      repeat($.statement),
      '}',
      optional('}'),
    ),

    let_statement: $ => seq(
      optional('pub'),
      choice(
        seq(
          'let',
          optional('mut'),
          field('name', $.identifier),
          optional(seq(':', field('type', $.type))),
          choice('=', ':='),
        ),
        seq(field('name', $.identifier), ':='),
      ),
      field('value', $.expression),
      ';',
    ),

    assign_statement: $ => seq(
      field('target', $.expression),
      choice('=', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^='),
      field('value', $.expression),
      ';',
    ),

    incdec_statement: $ => seq(
      field('target', $.expression),
      choice('++', '--'),
      ';',
    ),

    if_statement: $ => prec.right(seq(
      'if',
      field('condition', $.expression),
      field('consequence', $.block),
      optional(seq('else', choice($.if_statement, $.block))),
    )),

    while_statement: $ => seq(
      'while',
      field('condition', $.expression),
      field('body', $.block),
    ),

    for_statement: $ => choice(
      // for i in a..b { } / a..=b
      seq(
        'for',
        field('variable', $.identifier),
        'in',
        field('start', $.expression),
        choice('..', '..='),
        field('end', $.expression),
        field('body', $.block),
      ),
      // for x in xs { }
      seq(
        'for',
        field('variable', $.identifier),
        'in',
        field('collection', $.expression),
        field('body', $.block),
      ),
      // for init; cond; post { }
      seq(
        'for',
        optional(seq(
          choice($.let_statement, $.assign_statement, $.incdec_statement, $.expression_statement),
        )),
        optional(field('condition', $.expression)),
        ';',
        optional(choice(
          seq($.expression, choice('=', '+=', '-=', '*=', '/=', '%='), $.expression),
          seq($.expression, choice('++', '--')),
          $.expression,
        )),
        field('body', $.block),
      ),
      // for cond { }
      seq(
        'for',
        field('condition', $.expression),
        field('body', $.block),
      ),
    ),

    return_statement: $ => seq(
      'return',
      optional(field('value', $.expression)),
      ';',
    ),

    break_statement: $ => seq('break', ';'),
    continue_statement: $ => seq('continue', ';'),

    defer_statement: $ => seq(
      'defer',
      field('call', $.expression),
      ';',
    ),

    const_statement: $ => seq(
      optional('pub'),
      'const',
      field('name', $.identifier),
      optional(seq(':', field('type', $.type))),
      '=',
      field('value', $.expression),
      ';',
    ),

    go_statement: $ => seq(
      'go',
      field('call', $.expression),
      ';',
    ),

    // colorgirl: sunny::mod::<neon> = color_yellow::mod::<neon>;
    colorgirl_def_statement: $ => prec(1, seq(
      field('name', $.identifier),
      '::mod::<',
      field('mod', $.identifier),
      '>',
      '=',
      field('value', $.expression),
      ';',
    )),

    match_statement: $ => seq(
      'match',
      field('value', $.expression),
      '{',
      repeat($.match_arm),
      '}',
      optional('}'),
    ),

    match_arm: $ => seq(
      $.match_pattern,
      '=>',
      $.block,
    ),

    match_pattern: $ => choice(
      '_',
      $.number_literal,
      $.float_literal,
      $.string_literal,
      $.char_literal,
      $.bool_literal,
      $.enum_value,
      seq('-', choice($.number_literal, $.float_literal)),
      $.identifier,
    ),

    consultate_statement: $ => seq(
      'consultate::',
      '(',
      field('value', $.expression),
      ')',
      '{',
      repeat($.consultate_arm),
      '}',
      optional('}'),
    ),

    consultate_arm: $ => seq(
      $.consultate_pattern,
      '=>',
      $.block,
    ),

    consultate_pattern: $ => choice(
      '_',
      seq(
        $.identifier,
        optional(seq('<', commaSep($.type), '>')),
        '::',
        $.identifier,
        optional(seq('(', commaSep($.identifier), ')')),
      ),
      seq(
        $.identifier,
        optional(seq('(', commaSep($.identifier), ')')),
      ),
    ),

    expression_statement: $ => seq($.expression, ';'),

    empty_statement: $ => ';',

    // ---- expressions ---------------------------------------------------
    expression: $ => choice(
      prec(-1, $.try_expression),
      prec(1, $.or_expression),
      prec(2, $.and_expression),
      prec(3, $.bitor_expression),
      prec(4, $.bitxor_expression),
      prec(5, $.bitand_expression),
      prec(6, $.equality_expression),
      prec(7, $.comparison_expression),
      prec(8, $.shift_expression),
      prec(9, $.additive_expression),
      prec(10, $.multiplicative_expression),
      prec(11, $.unary_expression),
      prec(12, $.postfix_expression),
      $.primary_expression,
    ),

    try_expression: $ => prec.left(seq(
      $.expression,
      '?',
    )),

    or_expression: $ => prec.left(seq(
      $.expression, '||', $.expression,
    )),

    and_expression: $ => prec.left(seq(
      $.expression, '&&', $.expression,
    )),

    bitor_expression: $ => prec.left(seq(
      $.expression, '|', $.expression,
    )),

    bitxor_expression: $ => prec.left(seq(
      $.expression, '^', $.expression,
    )),

    bitand_expression: $ => prec.left(seq(
      $.expression, '&', $.expression,
    )),

    shift_expression: $ => prec.left(seq(
      $.expression, choice('<<', '>>'), $.expression,
    )),

    equality_expression: $ => prec.left(seq(
      $.expression, choice('==', '!='), $.expression,
    )),

    comparison_expression: $ => prec.left(seq(
      $.expression, choice('<', '<=', '>', '>='), $.expression,
    )),

    additive_expression: $ => prec.left(seq(
      $.expression, choice('+', '-'), $.expression,
    )),

    multiplicative_expression: $ => prec.left(seq(
      $.expression, choice('*', '/', '%'), $.expression,
    )),

    unary_expression: $ => prec.right(seq(
      choice('-', '!', '~'),
      $.expression,
    )),

    postfix_expression: $ => prec.left(choice(
      seq(
        $.expression,
        '.',
        field('field', $.identifier),
      ),
      prec(1, seq(
        $.expression,
        '.',
        field('method', $.identifier),
        optional(seq('<', commaSep($.type), '>')),
        '(',
        optional(commaSep($.expression)),
        ')',
      )),
      seq(
        $.expression,
        '[',
        field('index', $.expression),
        ']',
      ),
      seq(
        $.expression,
        '[',
        optional($.expression),
        choice('..', '..='),
        optional($.expression),
        ']',
      ),
      seq(
        $.expression,
        optional(seq('<', commaSep($.type), '>')),
        '(',
        optional(commaSep($.expression)),
        ')',
      ),
    )),

    primary_expression: $ => choice(
      'super',
      'ex_cmd_&_lang',
      $.brace_path,
      $.number_literal,
      $.float_literal,
      $.string_literal,
      $.char_literal,
      $.bool_literal,
      'map_string',
      $.identifier,
      seq($.identifier, seq('<', commaSep($.type), '>')),
      $.enum_value,
      $.color_mod_expression,
      $.json_literal,
      $.map_string_literal,
      $.array_literal,
      $.lambda_literal,
      $.parenthesized_expression,
    ),

    brace_path: $ => prec(1, seq(
      '{',
      choice('.', '/', $.identifier),
      repeat(choice($.identifier, '.', '/')),
      '}',
    )),

    // colorgirl neon form: color_red::mod::<neon>
    color_mod_expression: $ => seq(
      field('color', $.identifier),
      '::mod::<',
      field('mod', $.identifier),
      '>',
    ),

    enum_value: $ => seq(
      field('enum', $.identifier),
      optional(seq('<', commaSep($.type), '>')),
      '::',
      field('variant', $.identifier),
      optional(seq('(', commaSep($.expression), ')')),
    ),

    array_literal: $ => seq(
      '[',
      optional(commaSep($.expression)),
      optional(','),
      ']',
    ),

    lambda_literal: $ => choice(
      seq(
        '|',
        $.type_parameters,
        '|',
        optional(commaSep($.lambda_parameter)),
        '|',
        optional(seq('->', field('return_type', $.type))),
        field('body', $.block),
      ),
      seq(
        '|',
        $.type_parameters,
        '||',
        optional(seq('->', field('return_type', $.type))),
        field('body', $.block),
      ),
      seq(
        '|',
        $.type_parameters,
        commaSep($.lambda_parameter),
        '|',
        optional(seq('->', field('return_type', $.type))),
        field('body', $.block),
      ),
      seq(
        '|',
        optional(commaSep($.lambda_parameter)),
        '|',
        optional(seq('->', field('return_type', $.type))),
        field('body', $.block),
      ),
      seq(
        '||',
        optional(seq('->', field('return_type', $.type))),
        field('body', $.block),
      ),
    ),

    lambda_parameter: $ => seq(
      optional('mut'),
      field('name', $.identifier),
      optional(seq(':', field('type', $.type))),
    ),

    parenthesized_expression: $ => seq('(', $.expression, ')'),

    number_literal: $ => /\d[\d_]*|0x[0-9a-fA-F_]+/,
    float_literal: $ => /\d[\d_]*\.\d+([eE][+-]?\d+)?|\d+(\.\d+)?[eE][+-]?\d+/,
    string_literal: $ => /"([^"\\\n]|\\.)*"/,
    char_literal: $ => /'([^'\\\n]|\\.)'/,
    bool_literal: $ => choice('true', 'false'),

    identifier: $ => /[A-Za-z_][A-Za-z0-9_]*/,
  },
});

function commaSep(rule) {
  return seq(rule, repeat(seq(',', rule)));
}
