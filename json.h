// json.h -- v0.0.1 -- JSON value extractor
//
// Inspired by:
// - https://gitlab.com/bztsrc/jsonc
//
// A single-header C library for extracting values from JSON strings
// by their paths (e.g., "results.0.name").
//
// --------------------------------------------------------------

#ifndef JSON_H
#define JSON_H

#include <stddef.h>

#ifndef JSON_MAXPATHLEVEL
#define JSON_MAXPATHLEVEL 32
#endif // JSON_MAXPATHLEVEL

#ifndef JSON_STRINGIFY_OBJECTS_AND_ARRAYS
#define JSON_STRINGIFY_OBJECTS_AND_ARRAYS 0
#endif // JSON_STRINGIFY_OBJECTS_AND_ARRAYS

#ifndef JSON_RETURN_ARRAYS_WRAPPED_WITH_TOTAL
#define JSON_RETURN_ARRAYS_WRAPPED_WITH_TOTAL 1
#endif // JSON_RETURN_ARRAYS_WRAPPED_WITH_TOTAL

/**
 * Fetches a single value from a JSON string by its path.
 *
 * @param jsonstr The null-terminated JSON string to parse.
 * @param key The path to the value (e.g., "results.0.name").
 * @return A new, heap-allocated string containing the value,
 *         or NULL for null literals. Caller must free.
 */
char *json_get(const char *jsonstr, const char *key);

/**
 * Fetches multiple values from a JSON string by their paths.
 *
 * @param jsonstr The null-terminated JSON string to parse.
 * @param keys An array of key path strings. (e.g., "results.0.name")
 * @param key_count The number of keys in the `keys` array.
 * @return An array of heap-allocated strings containing the values.
 *         The size of the array is `key_count`.
 *         If a key is not found or is a null literal, the
 *         corresponding entry in the array will be NULL.
 *         Caller must free each string and the array itself.
 *         Returns NULL instead of array on error.
 */
char **json_gets(const char *jsonstr, const char **keys, size_t key_count);

#endif // JSON_H

//////////////////////////////

#ifdef JSON_IMPLEMENTATION

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Helper forward declarations

static int json_skip_whitespace(unsigned char **json_ptr);
static int json_skip_string_literal(unsigned char **json_ptr,
                                    int skip_closing_quote);
static int json_process_value(unsigned char *value_start_ptr,
                              unsigned char **path_keys, int *path_indices,
                              int *path_level, size_t key_count,
                              const char **keys, char **results,
                              size_t *matches_found);
static int update_path_state(unsigned char *json_ptr, int *path_indices,
                             int *path_level);

// Public function implementations

char *json_get(const char *jsonstr, const char *key) {
  if (!jsonstr || !key) {
    return NULL;
  }

  char **results = json_gets(jsonstr, &key, 1);
  if (!results) {
    return NULL;
  }

  char *result = results[0];
  free(results);
  return result;
}

char **json_gets(const char *jsonstr, const char **keys, size_t key_count) {
  if (!jsonstr || !keys || key_count == 0) {
    return NULL;
  }

  char **results = calloc(key_count, sizeof(char *));
  if (!results) {
    return NULL;
  }

  size_t matches_found = 0;

  unsigned char *json_ptr = (unsigned char *)jsonstr;
  unsigned char *value_start_ptr = NULL;

  unsigned char *path_keys[JSON_MAXPATHLEVEL + 1];
  int path_indices[JSON_MAXPATHLEVEL + 1] = {0};
  int path_level = 0; // (0 is root)
  int is_new_key = 1;

  while (1) {
    json_skip_whitespace(&json_ptr);

    // Store start of the key (for objects) or value (for arrays).
    if (is_new_key) {
      is_new_key = 0;
      path_keys[path_level] = value_start_ptr = json_ptr;
    }

    switch (*json_ptr) {
    case '\"':
      json_skip_string_literal(&json_ptr, 0);
      break;

    case ':': // Key/value separator
      json_ptr++;
      json_skip_whitespace(&json_ptr);
      value_start_ptr = json_ptr;
      json_ptr--;
      break;

    // End of value detected
    case 0:
    case ',':
    case '{':
    case '[':
    case '}':
    case ']': {
      int result = json_process_value(value_start_ptr, path_keys, path_indices,
                                      &path_level, key_count, keys, results,
                                      &matches_found);

      if (result < 0) {
        // Error occurred
        for (size_t i = 0; i < key_count; i++) {
          free(results[i]);
        }
        free(results);
        return NULL;
      } else if (result > 0) {
        // All matches found, can exit early
        break;
      }

      if (update_path_state(json_ptr, path_indices, &path_level) == 1) {
        return results;
      }

      is_new_key = 1;
      break;
    }
    }

    json_ptr++; // Move to the next character
  }
}

// Helper function implementations

static int json_skip_whitespace(unsigned char **json_ptr) {
  while (**json_ptr && **json_ptr <= ' ') {
    (*json_ptr)++;
  }
  return 0;
}

static int json_skip_string_literal(unsigned char **json_ptr,
                                    int skip_closing_quote) {
  (*json_ptr)++; // Skip opening quote
  while (**json_ptr && **json_ptr != '\"') {
    if (**json_ptr == '\\') {
      (*json_ptr)++;
      if (!**json_ptr)
        break;
    }
    (*json_ptr)++;
  }
  if (skip_closing_quote && **json_ptr) {
    (*json_ptr)++; // Skip closing quote
  }
  return 0;
}

static int json_process_value(unsigned char *value_start_ptr,
                              unsigned char **path_keys, int *path_indices,
                              int *path_level, size_t key_count,
                              const char **keys, char **results,
                              size_t *matches_found) {
  if (*value_start_ptr == ',' || *value_start_ptr == '}' ||
      *value_start_ptr == ']'
#if JSON_STRINGIFY_OBJECTS_AND_ARRAYS == 0
      || *value_start_ptr == '{' || *value_start_ptr == '['
#endif
  ) {
    return 0; // Not a value to be processed
  }

  int path_start_index = 1;

  // Loop through *requested* paths and our *current* JSON path
  for (size_t k = 0; k < key_count; k++) {
    if (results[k] != NULL) {
      continue; // Skip already found keys
    }

    const char *key_ptr = keys[k]; // Reset key pointer to start of key string

    int i;
    for (i = path_start_index; i <= *path_level && *key_ptr; i++) {
      if (i != path_start_index) { // Move past separator
        if (*key_ptr == '.') {
          key_ptr++;
        } else {
          break; // Expected separator not found
        }
      }

      // Check if current JSON path element is an object key
      if (path_keys[i][0] == '\"' && path_keys[i] != value_start_ptr) {
        unsigned char *key_start = path_keys[i] + 1;
        unsigned char *key_end = key_start - 1;
        json_skip_string_literal(&key_end, 0);

        size_t key_length = key_end - key_start;
        if (memcmp(key_ptr, key_start, key_length) != 0 ||
            (key_ptr[key_length] != '.' && key_ptr[key_length] != 0)) {
          break; // Key name doesn't match
        }
        key_ptr += (key_length); // Advance key pointer
      } else if (*key_ptr >= '0' && *key_ptr <= '9' &&
                 atoi(key_ptr) == path_indices[i]) {
        while (*key_ptr && *key_ptr != '.') {
          key_ptr++;
        }
      } else {
        break;
      }
    }

#if JSON_STRINGIFY_OBJECTS_AND_ARRAYS || JSON_RETURN_ARRAYS_WRAPPED_WITH_TOTAL
    size_t array_total_items = 0;
#endif

    // Match found for this key (keys[k])
    if (!*key_ptr && i == *path_level + 1) {
      unsigned char *result_start = NULL;
      unsigned char *result_end = NULL;

      switch (*value_start_ptr) {
#if JSON_STRINGIFY_OBJECTS_AND_ARRAYS == 1
      case '{':
      case '[': {
        result_start = result_end = value_start_ptr;
        int container_depth = 1;

        result_end++; // Skip open bracket

        json_skip_whitespace(&result_end);
        if (*result_start == '[' && *result_end != ']') {
          array_total_items = 1; // At least one element for arrays
        }

        while (*result_end && container_depth > 0) {
          switch (*result_end) {
          case '\"': // Skip strings to avoid counting inner braces
            json_skip_string_literal(&result_end, 1);
            break;
          case '{':
          case '[':
            container_depth++;
            result_end++;
            break;
          case '}':
          case ']':
            container_depth--;
            result_end++;
            break;
          case ',':
            if (*result_start == '[' && container_depth == 1) {
              array_total_items++;
            }
            result_end++;
            break;
          default:
            result_end++;
            break;
          }
        }
        break;
      }
#endif
      case '\"': // String value
        result_start = result_end = value_start_ptr;
        result_start++; // Skip opening quote
        json_skip_string_literal(&result_end, 0);
        break;
      case 'n': // `null` literal
        result_start = result_end = NULL;
        break;
      default: // Other literals (number, true, false)
        result_start = result_end = value_start_ptr;
        while (*result_end && *result_end > ' ' && *result_end != ',' &&
               *result_end != ']' && *result_end != '}') {
          result_end++;
        }
        break;
      }

      // Allocate and store the found value
      if (result_start != NULL && result_end >= result_start) {
        size_t len = result_end - result_start;
        results[k] = (char *)malloc(len + 1);
        if (results[k]) {
          memcpy(results[k], result_start, len);
          results[k][len] = '\0';
        } else {
          return -1; // Memory allocation failure
        }

#if JSON_RETURN_ARRAYS_WRAPPED_WITH_TOTAL == 1
        if (*result_start == '[') {
          char *items = results[k];

          // calculate new total of wrapper
          const char *wrapper_prefix = "{\"total\":";
          const char *wrapper_items = ",\"items\":";
          const char *wrapper_suffix = "}";
          size_t wrapper_len = strlen(wrapper_prefix) + strlen(wrapper_items) +
                               strlen(items) + strlen(wrapper_suffix) + 1;

          // calc and add space for total digits chars
          size_t temp = array_total_items;
          do {
            wrapper_len += 1;
            temp /= 10;
          } while (temp > 0);

          results[k] = (char *)malloc(wrapper_len);
          if (results[k]) {
            snprintf(results[k], wrapper_len, "%s%zu%s%s%s", wrapper_prefix,
                     array_total_items, wrapper_items, items, wrapper_suffix);
            free(items);
          } else {
            free(items);
            return -1; // Memory allocation failure
          }
        }
#endif
      }

      matches_found++;
    }
  } // End loop over all requested keys

  if (*matches_found == key_count) {
    return 1; // All keys found, stop processing
  }

  return 0;
}

static int update_path_state(unsigned char *json_ptr, int *path_indices,
                             int *path_level) {
  switch (*json_ptr) {
  case 0: // End of string
    return 1;
  case '{':
  case '[': // Going down a level
    if (*path_level >= JSON_MAXPATHLEVEL) {
      return 1; // Exceeded max path levels
    }
    (*path_level)++;
    path_indices[*path_level] = 0;
    break;
  case '}':
  case ']': // Going up a level
    (*path_level)--;
    break;
  case ',': // Moving to the next item in an array or object
    path_indices[*path_level]++;
    break;
  }

  return 0;
}

#endif // JSON_IMPLEMENTATION

//
// Copyright (C) 2025 Nathan Doolan <n@doolan.dev>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of
// this software and associated documentation files (the "Software"), to deal in
// the Software without restriction, including without limitation the rights to
// use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
// of the Software, and to permit persons to whom the Software is furnished to do
// so, subject to the following conditions:

// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.

// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
