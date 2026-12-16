#include "tree_sitter/parser.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* External scanner for start_coding("lang") { ... } blocks.
 *
 * The body is foreign source code in an arbitrary language, so it
 * cannot be tokenized by this grammar. Instead the whole body is
 * one opaque token: everything from just after the opening brace
 * up to (but not including) its matching closing brace. Braces
 * inside strings, char literals, and comments do not count,
 * mirroring the capture rule in the RoLang parser itself
 * (SPEC 10.16). */

enum TokenType { CODE_BLOCK_CONTENT };

void *tree_sitter_rolang_external_scanner_create(void) { return NULL; }

void tree_sitter_rolang_external_scanner_destroy(void *payload) {
    (void)payload;
}

unsigned tree_sitter_rolang_external_scanner_serialize(void *payload, char *buffer) {
    (void)payload;
    (void)buffer;
    return 0;
}

void tree_sitter_rolang_external_scanner_deserialize(void *payload, const char *buffer,
                                                     unsigned length) {
    (void)payload;
    (void)buffer;
    (void)length;
}

static void consume_quoted(TSLexer *lexer, int32_t quote) {
    lexer->advance(lexer, true); /* opening quote */
    while (!lexer->eof(lexer)) {
        int32_t c = lexer->lookahead(lexer);
        lexer->advance(lexer, true);
        if (c == '\\' && quote != '`') {
            if (!lexer->eof(lexer)) lexer->advance(lexer, true);
            continue;
        }
        if (c == quote) break;
        if (c == '\n' && quote != '`') break; /* unterminated: bail at EOL */
    }
}

bool tree_sitter_rolang_external_scanner_scan(void *payload, TSLexer *lexer,
                                              const bool *valid_symbols) {
    (void)payload;
    if (!valid_symbols[CODE_BLOCK_CONTENT]) return false;

    int depth = 1; /* the opening brace was just consumed */
    bool any = false;
    while (!lexer->eof(lexer)) {
        int32_t c = lexer->lookahead(lexer);
        if (c == '{') {
            depth++;
            lexer->advance(lexer, true);
            any = true;
        } else if (c == '}') {
            if (depth == 1) {
                if (!any) return false; /* empty block: let '}' match */
                lexer->mark_end(lexer);
                return true;
            }
            depth--;
            lexer->advance(lexer, true);
            any = true;
        } else if (c == '"' || c == '\'' || c == '`') {
            consume_quoted(lexer, c);
            any = true;
        } else if (c == '/') {
            lexer->advance(lexer, true);
            any = true;
            int32_t d = lexer->eof(lexer) ? 0 : lexer->lookahead(lexer);
            if (d == '/') {
                while (!lexer->eof(lexer) && lexer->lookahead(lexer) != '\n')
                    lexer->advance(lexer, true);
            } else if (d == '*') {
                lexer->advance(lexer, true);
                int32_t prev = 0;
                while (!lexer->eof(lexer)) {
                    int32_t e = lexer->lookahead(lexer);
                    lexer->advance(lexer, true);
                    if (prev == '*' && e == '/') break;
                    prev = e;
                }
            }
            /* otherwise a lone '/' was consumed; loop continues */
        } else {
            lexer->advance(lexer, true);
            any = true;
        }
    }
    return false;
}
