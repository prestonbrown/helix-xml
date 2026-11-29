/**
 * @file lv_xml_strict.c
 *
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 356C LLC
 */

/*********************
 *      INCLUDES
 *********************/
#include "lv_xml_strict_private.h"
#if LV_USE_XML

#include <lvgl.h>

/**********************
 *  STATIC PROTOTYPES
 **********************/
static bool is_ident_char(char c);
static bool value_names(const char * value, const char * name);

/**********************
 *  STATIC VARIABLES
 **********************/

static bool strict_on = LV_XML_STRICT_BINDINGS_DEFAULT;
static uint32_t unresolved_count;
static lv_xml_unresolved_cb_t unresolved_cb;
static void * unresolved_cb_user_data;
/** The innermost parse in progress; NULL outside any parse. */
static lv_xml_parser_state_t * active_state;

/**********************
 *   GLOBAL FUNCTIONS
 **********************/

void lv_xml_set_strict(bool en)
{
    strict_on = en;
}

bool lv_xml_get_strict(void)
{
    return strict_on;
}

void lv_xml_set_unresolved_cb(lv_xml_unresolved_cb_t cb, void * user_data)
{
    unresolved_cb = cb;
    unresolved_cb_user_data = user_data;
}

uint32_t lv_xml_get_unresolved_count(void)
{
    return unresolved_count;
}

void lv_xml_reset_unresolved_count(void)
{
    unresolved_count = 0;
}

lv_xml_parser_state_t * lv_xml_strict_enter(lv_xml_parser_state_t * state)
{
    lv_xml_parser_state_t * prev = active_state;
    active_state = state;
    return prev;
}

void lv_xml_strict_leave(lv_xml_parser_state_t * prev)
{
    active_state = prev;
}

bool lv_xml_strict_report(lv_xml_unresolved_kind_t kind, const char * name)
{
    if(!strict_on) return false;

    lv_xml_parser_state_t * state = active_state;
    if(state == NULL || state->strict_attrs == NULL || name == NULL || name[0] == '\0') return false;

    /* The attribute that wrote the name: an exact value first (bind_text="x"),
     * then one naming it inside an expression (cond="x gt 0"). */
    const char ** attrs = state->strict_attrs;
    const char * attr = NULL;
    const char * value = NULL;
    for(uint32_t i = 0; attrs[i] && attrs[i + 1]; i += 2) {
        if(lv_streq(attrs[i + 1], name)) {
            attr = attrs[i];
            value = attrs[i + 1];
            break;
        }
    }
    for(uint32_t i = 0; attr == NULL && attrs[i] && attrs[i + 1]; i += 2) {
        if(value_names(attrs[i + 1], name)) {
            attr = attrs[i];
            value = attrs[i + 1];
            break;
        }
    }
    if(attr == NULL) return false;

    if(unresolved_count < UINT32_MAX) unresolved_count++;

    lv_xml_unresolved_t info;
    info.kind = kind;
    info.component = state->scope.name ? state->scope.name : "?";
    info.element = state->strict_element ? state->strict_element : "?";
    info.attribute = attr;
    info.value = value;
    info.name = name;

    /* A callback that declines (returns false) gets the engine's own line. */
    if(unresolved_cb == NULL || !unresolved_cb(&info, unresolved_cb_user_data)) {
        LV_LOG_ERROR("Unresolved %s `%s`: <%s %s=\"%s\"> in `%s` is not bound",
                     kind == LV_XML_UNRESOLVED_SUBJECT ? "subject" : "event callback",
                     name, info.element, attr, value, info.component);
    }
    return true;
}

/**********************
 *   STATIC FUNCTIONS
 **********************/

static bool is_ident_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

/** True if @p name occurs in @p value as a whole identifier. */
static bool value_names(const char * value, const char * name)
{
    size_t n = lv_strlen(name);
    for(const char * p = value; *p; p++) {
        if(p != value && is_ident_char(p[-1])) continue;
        if(lv_strncmp(p, name, n) != 0) continue;
        if(!is_ident_char(p[n])) return true;
    }
    return false;
}

#endif /* LV_USE_XML */
