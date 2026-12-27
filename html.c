#include "../python/py_common.h"
#include <zx.h>
#define ZIRAN_HTML_API static
#include "../text/html/storage.c"
#include "../text/html/references.c"

static Value escape_html(Value context, Value args) {
  (void)context;
  Value kw;
  size_t count = py_split_args(args, &kw);
  Value text = py_require_arg(args, count, 0, kw, "s");
  int quote = zx_truth(py_arg(args, count, 1, kw, "quote", zx_bool(1)));
  if (!zxv_is_string(text) || count > 2) {
    py_throw("TypeError", "expected HTML string and optional quote flag");
  }
  size_t n = 0;
  char *src = py_cstr(text, &n);
  char *out = n <= (SIZE_MAX - 1) / 6 ? malloc(n * 6 + 1) : NULL;
  if (!out) {
    free(src);
    py_throw("MemoryError", "HTML string too long");
  }
  size_t used = 0;
  for (size_t i = 0; i < n; i++) {
    const char *entity = NULL;
    switch (src[i]) {
    case '&':
      entity = "&amp;";
      break;
    case '<':
      entity = "&lt;";
      break;
    case '>':
      entity = "&gt;";
      break;
    case '"':
      if (quote) {
        entity = "&quot;";
      }
      break;
    case '\'':
      if (quote) {
        entity = "&#x27;";
      }
      break;
    }
    if (entity) {
      size_t len = strlen(entity);
      memcpy(out + used, entity, len);
      used += len;
    } else {
      out[used++] = src[i];
    }
  }
  out[used] = 0;
  Value result = py_str_n(out, used);
  free(src);
  free(out);
  return result;
}

/* Numeric references follow the HTML mapping for C1 and invalid Unicode.
 * Python additionally drops noncharacters and disallowed C0 controls. */
static Value numeric_html(Value text, size_t *at, size_t end) {
  size_t start = *at + 1;
  int base = 10;
  if (start < end &&
      (zx_char_code(text, start) == 'x' || zx_char_code(text, start) == 'X')) {
    start++;
    base = 16;
  }
  unsigned point = 0;
  size_t i = start;
  while (i < end) {
    unsigned c = zx_char_code(text, i);
    int d = c <= 127 ? digit(c) : -1;
    if (d < 0 || d >= base) {
      break;
    }
    if (point <= 0x10ffff) {
      point = point * base + d;
    }
    i++;
  }
  if (i == start) {
    return zx_undefined();
  }
  if (base == 10 && i - start > 4300) {
    py_throw_val(
        "ValueError",
        zx_join(
            "Exceeds the limit (4300 digits) for integer string conversion: value has ",
            py_digits(i - start),
            " digits; use sys.set_int_max_str_digits() to increase the limit"));
  }
  *at = i + (i < end && zx_char_code(text, i) == ';');
  if (!point || point > 0x10ffff || (point >= 0xd800 && point <= 0xdfff)) {
    point = 0xfffd;
  } else if (point >= 128 && point <= 159) {
    point = html_windows_1252(point);
  } else if (point < 9 || point == 11 || (point > 13 && point < 32) || point == 127 ||
             (point >= 0xfdd0 && point <= 0xfdef) || (point & 0xffff) >= 0xfffe) {
    return zx("");
  }
  return py_string_character(point);
}

/* Use the shared HTML tokenizer's longest match in text mode. A name uses
 * only ASCII and expands to at most two Unicode scalar values. */
static Value named_html(Value text, size_t *at, size_t end) {
  char name[HTML_NAMED_REFERENCE_MAX], bytes[8];
  size_t n = 0;
  while (n < sizeof name && *at + n < end) {
    unsigned unit = zx_char_code(text, *at + n);
    if (unit > 127 || (!alphanumeric(unit) && unit != ';')) {
      break;
    }
    name[n++] = unit;
    if (unit == ';') {
      break;
    }
  }
  HtmlParser parser = {
      .input = name, .length = n, .buffer = bytes, .buffer_capacity = sizeof bytes};
  if (!named_reference(&parser, 0)) {
    return zx_undefined();
  }
  *at += parser.cursor;
  return py_str_n(bytes, parser.buffer_length);
}

static Value unescape_html(Value context, Value args) {
  (void)context;
  Value kw;
  size_t n = py_split_args(args, &kw);
  const char *names[] = {"s"};
  py_validate_keywords(kw, n, names, 1);
  if (n > 1) {
    py_throw("TypeError", "unescape() takes 1 positional argument");
  }
  Value text = py_require_arg(args, n, 0, kw, "s");
  if (py_is_bytes(text)) {
    py_throw("TypeError", "a bytes-like object is required, not 'str'");
  }
  if (!zxv_is_string(text)) {
    py_throw_val("TypeError", zx_join("argument of type '", py_type_name(text),
                                      "' is not iterable"));
  }
  size_t start = 0, length = zx_length(text);
  Value parts = zx_array();
  for (size_t i = 0; i + 1 < length; i++) {
    if (zx_char_code(text, i) != '&') {
      continue;
    }
    size_t at = i + 1;
    Value piece = zx_char_code(text, at) == '#' ? numeric_html(text, &at, length)
                                                : named_html(text, &at, length);
    if (!zx_equal(piece, zx_undefined())) {
      if (i > start) {
        zxv_append(parts, zxv_units(text, start, i - start));
      }
      zxv_append(parts, piece);
      start = at;
      i = at - 1;
    }
  }
  if (!start) {
    return text;
  }
  zxv_append(parts, zxv_units_after(text, start));
  return zxv_join_items(parts, zx(""));
}

static void zx_module_init(void) {
  zxv_export("unescape", zxv_bind(unescape_html, zx_null()));
  zxv_export("escape", zxv_bind(escape_html, zx_null()));
}
