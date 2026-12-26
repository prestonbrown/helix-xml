/**
 * @file lv_xml_obj_parser.c
 *
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2025 LVGL Kft
 * SPDX-FileCopyrightText: 2026 356C LLC
 */

/*********************
 *      INCLUDES
 *********************/
#include "lv_xml_obj_parser.h"
#if LV_USE_XML

#include <lvgl.h>
#include <string.h>
#include <lvgl_private.h>
#include "../lv_xml_private.h"
#include "../lv_xml_expr.h"
#include "../lv_xml_bind_compose.h"

/*********************
 *      DEFINES
 *********************/
#include "../lv_xml_globals.h"
#define lv_event_xml_store_timeline lv_xml_event_store_timeline

/**********************
 *      TYPEDEFS
 **********************/

/*Duplication from lv_obj.c as lv_obj_add_screen_create_event needs to be
 * reimplemented here slightly differently */
typedef struct {
    lv_screen_load_anim_t anim_type;
    uint32_t duration;
    uint32_t delay;
    const char * screen_name;
} screen_load_anim_dsc_t;

/** One inline color the XML author wrote, and the color that write produced.
 *  `const_name` is the global const it came from, or NULL for a literal. */
typedef struct {
    lv_style_prop_t prop;
    lv_style_selector_t selector;
    lv_color_t last_applied;
    char * const_name;
} token_style_entry_t;

typedef struct {
    token_style_entry_t * entries;
    uint32_t count;
} token_style_record_t;

typedef struct {
    const char * timeline_name;
    const char * target_name;
    uint32_t delay;
    bool reverse;
    lv_obj_t * base_obj; /**< Get the objs by name from here (the view) */
} play_anim_dsc_t;

/**********************
 *  STATIC PROTOTYPES
 **********************/
static void key_nav_start_marker_cb(lv_event_t * e);
static lv_obj_flag_t flag_to_enum(const char * txt);
static bool apply_styles(lv_xml_parser_state_t * state, lv_obj_t * obj, const char * name, const char * value);
static void token_style_note(lv_xml_parser_state_t * state, lv_obj_t * obj, const char * prop_name,
                             lv_style_selector_t selector, const char * value);
static void authored_style_note(lv_obj_t * obj, lv_style_prop_t prop, lv_style_selector_t selector,
                                const char * const_name);
static void screen_create_on_trigger_event_cb(lv_event_t * e);
static void screen_load_on_trigger_event_cb(lv_event_t * e);
static void delete_on_screen_unloaded_event_cb(lv_event_t * e);
static void free_screen_create_user_data_on_delete_event_cb(lv_event_t * e);
static void play_anim_on_trigger_event_cb(lv_event_t * e);
static void free_play_anim_user_data_on_delete_event_cb(lv_event_t * e);
static size_t lv_xml_parse_parts_attr(const char * parts_str, lv_style_selector_t state_bits,
                                      lv_style_selector_t * out, size_t max);

/**********************
 *  STATIC VARIABLES
 **********************/

/**********************
 *      MACROS
 **********************/

/* Expands to
   if(prop_name[6] == 'h' && lv_streq(prop_name + 6, "height")) lv_obj_set_style_height(obj, value, selector)
   prop_name always starts with "style_" (apply_styles is reached only through
   that prefix), so each test compares the suffix, and a first-letter miss, the
   common case in this long chain, costs one byte compare. */
#define SET_STYLE_IF(prop, value) \
    if(prop_name[6] == (#prop)[0] && lv_streq(prop_name + 6, #prop)) lv_obj_set_style_##prop(obj, value, selector)

/**********************
 *   GLOBAL FUNCTIONS
 **********************/

void * lv_xml_obj_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_obj_create(lv_xml_state_get_parent(state));

    return item;
}

typedef enum {
    BITFIELD_CMP_EQ,
    BITFIELD_CMP_GT,
    BITFIELD_CMP_GE,
} bitfield_cmp_t;

static void bind_bitfield_cmp(lv_obj_t * obj, lv_subject_t * subject, lv_xml_bind_kind_t kind,
                              uint32_t bits, int32_t ref_value, bitfield_cmp_t cmp, bool inv);

void lv_xml_obj_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    void * item = lv_xml_state_get_item(state);

    lv_xml_attr_check_enter(state);

    for(int i = 0; attrs[i]; i += 2) {
        const char * name = attrs[i];
        const char * value = attrs[i + 1];
        size_t name_len = lv_strlen(name);

#if LV_USE_OBJ_NAME
        if(lv_streq("name", name)) {
            lv_obj_set_name(item, value);
        }
#endif
        /* Most attributes are styles, and none of lv_obj's own starts with
         * "style_", so they skip the chain below. */
        if(name_len > 6 && lv_memcmp("style_", name, 6) == 0 && apply_styles(state, item, name, value)) {
        }
        else if(lv_streq("x", name)) lv_obj_set_x(item, lv_xml_to_size(value));
        else if(lv_streq("y", name)) lv_obj_set_y(item, lv_xml_to_size(value));
        else if(lv_streq("width", name)) lv_obj_set_width(item, lv_xml_to_size(value));
        else if(lv_streq("height", name)) lv_obj_set_height(item, lv_xml_to_size(value));
        else if(lv_streq("align", name)) lv_obj_set_align(item, lv_xml_align_to_enum(value));
        else if(lv_streq("flex_flow", name)) lv_obj_set_flex_flow(item, lv_xml_flex_flow_to_enum(value));
        else if(lv_streq("flex_grow", name)) lv_obj_set_flex_grow(item, lv_xml_atoi(value));
        else if(lv_streq("ext_click_area", name)) lv_obj_set_ext_click_area(item, lv_xml_atoi(value));
        else if(lv_streq("scroll_snap_x", name)) lv_obj_set_scroll_snap_x(item, lv_xml_scroll_snap_to_enum(value));
        else if(lv_streq("scroll_snap_y", name)) lv_obj_set_scroll_snap_y(item, lv_xml_scroll_snap_to_enum(value));
        else if(lv_streq("scrollbar_mode", name)) lv_obj_set_scrollbar_mode(item, lv_xml_scrollbar_mode_to_enum(value));
        else if(lv_streq("scroll_dir", name)) lv_obj_set_scroll_dir(item, lv_xml_dir_to_enum(value));

        else if(lv_streq("hidden", name))               lv_obj_set_hidden(item, lv_xml_to_bool(value));
        else if(lv_streq("hidden_if_prop_eq", name)) {
            /* Format: "resolved_value|ref_value" — hide if resolved_value == ref_value.
             * By this point $prop references are already resolved by resolve_params(),
             * so value contains the final strings separated by pipe. */
            const char * sep = lv_strchr(value, '|');
            if(sep) {
                size_t val_len = (size_t)(sep - value);
                const char * ref = sep + 1;
                size_t ref_len = lv_strlen(ref);
                if(val_len == ref_len && (val_len == 0 || lv_memcmp(value, ref, val_len) == 0)) {
                    lv_obj_set_hidden(item, true);
                }
            }
            else {
                LV_LOG_WARN("hidden_if_prop_eq=\"%s\" has no `|` separator so it can never match; "
                            "the expected form is \"$prop|ref_value\"", value);
            }
        }
        else if(lv_streq("hidden_if_prop_not_eq", name)) {
            const char * sep = lv_strchr(value, '|');
            if(sep) {
                size_t val_len = (size_t)(sep - value);
                const char * ref = sep + 1;
                size_t ref_len = lv_strlen(ref);
                bool eq = (val_len == ref_len && (val_len == 0 || lv_memcmp(value, ref, val_len) == 0));
                if(!eq) {
                    lv_obj_set_hidden(item, true);
                }
            }
            else {
                LV_LOG_WARN("hidden_if_prop_not_eq=\"%s\" has no `|` separator so it can never match; "
                            "the expected form is \"$prop|ref_value\"", value);
            }
        }
        else if(lv_streq("hidden_if_empty", name)) {
            /* Shortcut for hidden_if_prop_eq="$prop|" — hide if resolved value is empty */
            if(value[0] == '\0') {
                lv_obj_set_hidden(item, true);
            }
        }
        else if(lv_streq("clickable", name))            lv_obj_set_clickable(item, lv_xml_to_bool(value));
        else if(lv_streq("click_focusable", name))      lv_obj_set_click_focusable(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("checkable", name))            lv_obj_set_checkable(item, lv_xml_to_bool(value));
        else if(lv_streq("scrollable", name))           lv_obj_set_scrollable(item, lv_xml_to_bool(value));
        else if(lv_streq("scroll_elastic", name))       lv_obj_set_scroll_elastic(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("scroll_momentum", name))      lv_obj_set_scroll_momentum(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("scroll_one", name))           lv_obj_set_scroll_one(item, lv_xml_to_bool(value));
        else if(lv_streq("scroll_chain_hor", name))     lv_obj_set_scroll_chain_hor(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("scroll_chain_ver", name))     lv_obj_set_scroll_chain_ver(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("scroll_chain", name))         lv_obj_set_scroll_chain(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("scroll_on_focus", name))      lv_obj_set_scroll_on_focus(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("scroll_with_arrow", name))    lv_obj_set_scroll_with_arrow(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("snappable", name))            lv_obj_set_snappable(item, lv_xml_to_bool(value));
        else if(lv_streq("press_lock", name))           lv_obj_set_press_lock(item, lv_xml_to_bool(value));
        else if(lv_streq("event_bubble", name))         lv_obj_set_event_bubble(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("event_trickle", name))        lv_obj_set_event_trickle(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("state_trickle", name))       lv_obj_set_state_trickle(item,
                                                                           lv_xml_to_bool(value));
        else if(lv_streq("gesture_bubble", name))       lv_obj_set_gesture_bubble(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("adv_hittest", name))          lv_obj_set_adv_hittest(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("ignore_layout", name))        lv_obj_set_ignore_layout(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("floating", name))             lv_obj_set_floating(item, lv_xml_to_bool(value));
        else if(lv_streq("send_draw_task_events", name))lv_obj_set_send_draw_task_events(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("overflow_visible", name))     lv_obj_set_overflow_visible(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("radio_button", name))         lv_obj_set_radio_button(item,
                                                                            lv_xml_to_bool(value));
        else if(lv_streq("flex_in_new_track", name))    lv_obj_set_flex_in_new_track(item,
                                                                            lv_xml_to_bool(value));

        else if(lv_streq("checked", name))  lv_obj_set_state(item, LV_STATE_CHECKED, lv_xml_to_bool(value));
        else if(lv_streq("focused", name))  lv_obj_set_state(item, LV_STATE_FOCUSED, lv_xml_to_bool(value));
        else if(lv_streq("focus_key", name)) lv_obj_set_state(item, LV_STATE_FOCUS_KEY, lv_xml_to_bool(value));
        else if(lv_streq("edited", name))   lv_obj_set_state(item, LV_STATE_EDITED, lv_xml_to_bool(value));
        else if(lv_streq("hovered", name))  lv_obj_set_state(item, LV_STATE_HOVERED, lv_xml_to_bool(value));
        else if(lv_streq("pressed", name))  lv_obj_set_state(item, LV_STATE_PRESSED, lv_xml_to_bool(value));
        else if(lv_streq("scrolled", name)) lv_obj_set_state(item, LV_STATE_SCROLLED, lv_xml_to_bool(value));
        else if(lv_streq("disabled", name)) lv_obj_set_state(item, LV_STATE_DISABLED, lv_xml_to_bool(value));

        /* moves_machine: the guard a control that commands the toolhead gets BY
         * CONSTRUCTION. It is the binding
         *   <bind_state_if_eq subject="machine_motion_blocked" state="disabled" ref_value="1"/>
         * and composes with every other state binding on the object, so an
         * element can carry it without knowing what else drives its state.
         * machine_motion_blocked is 1 while anything forbids moving the toolhead:
         * a job holding the machine, or spools lying on the bed.
         * The subject is app-registered; when it is absent the attribute is
         * inert rather than fatal, same as a hand-written binding would be. */
        else if(lv_streq("moves_machine", name)) {
            if(lv_xml_to_bool(value)) {
                lv_subject_t * subject = lv_xml_get_subject(&state->scope, "machine_motion_blocked");
                if(subject) {
                    bind_bitfield_cmp(item, subject, LV_XML_BIND_STATE, LV_STATE_DISABLED, 1,
                                      BITFIELD_CMP_EQ, false);
                }
            }
        }

        else if(lv_streq("key_nav_start", name)) lv_xml_set_key_nav_start(item, lv_xml_to_bool(value));

        else if(lv_streq("bind_checked", name)) {
            lv_subject_t * subject = lv_xml_get_subject(&state->scope, value);
            if(subject) {
                lv_obj_bind_checked(item, subject);
            }
            else {
                LV_LOG_WARN("Subject `%s` doesn't exist in lv_obj bind_checked", value);
            }
        }

        /* Not one of lv_obj's own. Recorded, not warned: the widget-specific
         * chain that called this one gets its turn next, and only an attribute
         * that EVERY chain missed is a typo. */
        else lv_xml_attr_check_miss(state, name);
    }
}

void * lv_obj_xml_style_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_style_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * name = lv_xml_get_value_of(attrs, "name");
    if(name == NULL) {
        /*Silently ignore this issue.
         *The name set to NULL if there there was no default value when resolving params*/
        return;
    }
    lv_xml_style_t * xml_style = lv_xml_get_style_by_name(&state->scope, name);
    if(xml_style == NULL) {
        LV_LOG_WARN("`%s` style is not found", name);
        return;
    }

    const char * selector_str = lv_xml_get_value_of(attrs, "selector");
    lv_style_selector_t selector = lv_xml_style_selector_text_to_enum(selector_str);

    void * item = lv_xml_state_get_parent(state);

    /* `parts="main,indicator,knob"` — same attribute <bind_style>,
     * <bind_style_if_*> and <bind_style_if> accept. Plain <style> used to read
     * only `selector`, so a documented `parts=` list silently applied the style
     * to LV_PART_MAIN and to nothing else. State bits from `selector` live in
     * the low 16 and are preserved across each part. */
    const char * parts_str = lv_xml_get_value_of(attrs, "parts");
    lv_style_selector_t parts[8];
    size_t n_parts = lv_xml_parse_parts_attr(parts_str, selector & 0xFFFF, parts, 8);
    if(n_parts > 0) {
        for(size_t i = 0; i < n_parts; i++) {
            lv_obj_add_style(item, &xml_style->style, parts[i]);
        }
    }
    else {
        lv_obj_add_style(item, &xml_style->style, selector);
    }
}

void * lv_obj_xml_remove_style_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_remove_style_apply(lv_xml_parser_state_t * state, const char ** attrs)
{

    const char * style_str = lv_xml_get_value_of(attrs, "name");
    const char * selector_str = lv_xml_get_value_of(attrs, "selector");

    lv_style_t * style = NULL;
    if(style_str) {
        lv_xml_style_t * xml_style = lv_xml_get_style_by_name(&state->scope, style_str);
        if(xml_style == NULL) {
            LV_LOG_WARN("No style found with name `%s`", style_str);
            return;
        }
        style = &xml_style->style;
    }

    lv_style_selector_t selector = lv_xml_style_selector_text_to_enum(selector_str);

    void * item = lv_xml_state_get_item(state);
    lv_obj_remove_style(item, style, selector);
}

void * lv_obj_xml_remove_style_all_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_remove_style_all_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_item(state);
    lv_obj_remove_style_all(item);
}

void * lv_obj_xml_event_cb_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_event_cb_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * trigger_str = lv_xml_get_value_of(attrs, "trigger");
    lv_event_code_t code = LV_EVENT_CLICKED;
    if(trigger_str) code = lv_xml_trigger_text_to_enum_value(trigger_str);
    if(code == LV_EVENT_LAST)  {
        LV_LOG_WARN("Couldn't add call function event because `%s` trigger is invalid.", trigger_str);
        return;
    }

    const char * cb_str = lv_xml_get_value_of(attrs, "callback");
    if(cb_str == NULL) {
        LV_LOG_WARN("callback is mandatory for event-call_function");
        return;
    }

    lv_obj_t * obj = lv_xml_state_get_parent(state);
    lv_event_cb_t cb = lv_xml_get_event_cb(&state->scope, cb_str);
    if(cb == NULL) {
        LV_LOG_WARN("Couldn't add call function event because `%s` callback is not found.", cb_str);
        return;
    }

    /* An empty user_data (a prop left at its "" default) carries nothing: the
     * callback gets NULL, as if the attribute were absent. */
    const char * user_data_str = lv_xml_get_value_of(attrs, "user_data");
    char * user_data = NULL;
    if(user_data_str && user_data_str[0] != '\0') user_data = lv_strdup(user_data_str);

    lv_obj_add_event_cb(obj, cb, code, user_data);
    if(user_data) lv_obj_add_event_cb(obj, lv_event_free_user_data_cb, LV_EVENT_DELETE, user_data);
}

void * lv_obj_xml_subject_toggle_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_subject_toggle_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    /*If the tag_name is */
    const char * subject_str =  lv_xml_get_value_of(attrs, "subject");
    const char * trigger_str =  lv_xml_get_value_of(attrs, "trigger");

    if(subject_str == NULL) {
        LV_LOG_WARN("`subject` is missing in <lv_obj-subject_toggle_event>");
        return;
    }

    lv_event_code_t trigger = LV_EVENT_CLICKED;
    if(trigger_str) trigger = lv_xml_trigger_text_to_enum_value(trigger_str);
    if(trigger == LV_EVENT_LAST)  {
        LV_LOG_WARN("Couldn't apply <lv_obj-subject_toggle_event> because `%s` trigger is invalid.", trigger_str);
        return;
    }

    lv_subject_t * subject = lv_xml_get_subject(&state->scope, subject_str);
    if(subject == NULL) {
        LV_LOG_WARN("Subject `%s` doesn't exist in <lv_obj-subject_toggle>", subject_str);
        return;
    }

    void * item = lv_xml_state_get_item(state);
    lv_obj_add_subject_toggle_event(item, subject, trigger);
}

void * lv_obj_xml_subject_set_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_subject_set_apply(lv_xml_parser_state_t * state, const char ** attrs)
{

    /*If the tag_name is */
    lv_subject_type_t subject_type = LV_SUBJECT_TYPE_NONE;
    if(lv_streq(state->tag_name, "lv_obj-subject_set_int_event") ||
       lv_streq(state->tag_name, "subject_set_int_event")) {
        subject_type = LV_SUBJECT_TYPE_INT;
    }
#if LV_USE_FLOAT
    else if(lv_streq(state->tag_name, "lv_obj-subject_set_float_event") ||
            lv_streq(state->tag_name, "subject_set_float_event")) {
        subject_type = LV_SUBJECT_TYPE_FLOAT;
    }
#endif
    else if(lv_streq(state->tag_name, "lv_obj-subject_set_string_event") ||
            lv_streq(state->tag_name, "subject_set_string_event")) {
        subject_type = LV_SUBJECT_TYPE_STRING;
    }
    else {
        LV_LOG_WARN("`%s` is not supported in <lv_obj-subject_set_event>", state->tag_name);
        return;
    }

    const char * subject_str =  lv_xml_get_value_of(attrs, "subject");
    const char * trigger_str =  lv_xml_get_value_of(attrs, "trigger");
    const char * value_str =  lv_xml_get_value_of(attrs, "value");

    if(subject_str == NULL) {
        LV_LOG_WARN("`subject` is missing in <lv_obj-subject_set_event>");
        return;
    }

    if(value_str == NULL) {
        LV_LOG_WARN("`value` is missing in <lv_obj-subject_set_event>");
        return;
    }

    lv_event_code_t trigger = LV_EVENT_CLICKED;
    if(trigger_str) trigger = lv_xml_trigger_text_to_enum_value(trigger_str);
    if(trigger == LV_EVENT_LAST)  {
        LV_LOG_WARN("Couldn't apply <subject_set_event> because `%s` trigger is invalid.", trigger_str);
        return;
    }

    lv_subject_t * subject = lv_xml_get_subject(&state->scope, subject_str);
    if(subject == NULL) {
        LV_LOG_WARN("Subject `%s` doesn't exist in <lv_obj-subject_set>", subject_str);
        return;
    }

    if(subject->type != subject_type) {
        LV_LOG_WARN("`%s` subject has incorrect type in <lv_obj-subject_set>", subject_str);
        return;
    }

    void * item = lv_xml_state_get_item(state);
    if(subject_type == LV_SUBJECT_TYPE_INT) {
        lv_obj_add_subject_set_int_event(item, subject, trigger, lv_xml_atoi(value_str));
    }
    else if(subject_type == LV_SUBJECT_TYPE_FLOAT) {
#if LV_USE_FLOAT
        lv_obj_add_subject_set_float_event(item, subject, trigger, lv_xml_atof(value_str));
#else
        LV_LOG_ERROR("Tried to add a subject of type float but LV_USE_FLOAT is not enabled");
#endif
    }
    else if(subject_type == LV_SUBJECT_TYPE_STRING) {
        lv_obj_add_subject_set_string_event(item, subject, trigger, value_str);
    }
}

void * lv_obj_xml_subject_increment_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_subject_increment_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * subject_str =  lv_xml_get_value_of(attrs, "subject");
    const char * trigger_str =  lv_xml_get_value_of(attrs, "trigger");
    const char * step_str =  lv_xml_get_value_of(attrs, "step");
    const char * min_value_str =  lv_xml_get_value_of(attrs, "min_value");
    const char * max_value_str =  lv_xml_get_value_of(attrs, "max_value");
    const char * rollover_str =  lv_xml_get_value_of(attrs, "rollover");

    if(subject_str == NULL) {
        LV_LOG_WARN("`subject` is missing in <lv_obj-subject_increment>");
        return;
    }

    if(step_str == NULL) step_str = "1";
    if(rollover_str == NULL) rollover_str = "false";

    lv_event_code_t trigger = LV_EVENT_CLICKED;
    if(trigger_str) trigger = lv_xml_trigger_text_to_enum_value(trigger_str);
    if(trigger == LV_EVENT_LAST)  {
        LV_LOG_WARN("Couldn't apply <lv_obj-subject_increment> because `%s` trigger is invalid.", trigger_str);
        return;
    }

    lv_subject_t * subject = lv_xml_get_subject(&state->scope, subject_str);
    if(subject == NULL) {
        LV_LOG_WARN("Subject `%s` doesn't exist in <lv_obj-subject_increment>", subject_str);
        return;
    }

    if(subject->type != LV_SUBJECT_TYPE_INT && subject->type != LV_SUBJECT_TYPE_FLOAT) {
        LV_LOG_WARN("`%s` subject should have integer type in <lv_obj-subject_increment>", subject_str);
        return;
    }

    void * item = lv_xml_state_get_item(state);

    int32_t step = lv_xml_atoi(step_str);
    lv_subject_increment_dsc_t * dsc = lv_obj_add_subject_increment_event(item, subject, trigger, step);

    if(min_value_str) lv_obj_set_subject_increment_event_min_value(item, dsc, lv_xml_atoi(min_value_str));
    if(max_value_str) lv_obj_set_subject_increment_event_max_value(item, dsc, lv_xml_atoi(max_value_str));
    if(rollover_str) lv_obj_set_subject_increment_event_rollover(item, dsc, lv_xml_to_bool(rollover_str));
}

void * lv_obj_xml_bind_style_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

/* Parse a `parts="main,indicator,knob"` comma-list into up to `max` part
 * selectors. State bits (focused/pressed/etc) parsed from the existing
 * `selector` attr are OR'd into each part. Returns the count parsed; 0
 * means "no parts attr — caller should fall back to single-selector mode". */
static size_t lv_xml_parse_parts_attr(const char * parts_str,
                                      lv_style_selector_t state_bits,
                                      lv_style_selector_t * out,
                                      size_t max)
{
    if(parts_str == NULL || parts_str[0] == '\0') return 0;
    char buf[128];
    lv_strncpy(buf, parts_str, sizeof(buf));
    char * bufp = buf;
    size_t n = 0;
    const char * tok = lv_xml_split_str(&bufp, ',');
    while(tok && n < max) {
        while(*tok == ' ') tok++; /* trim leading whitespace */
        lv_part_t part = lv_xml_style_part_to_enum(tok);
        out[n++] = (lv_style_selector_t)part | state_bits;
        tok = lv_xml_split_str(&bufp, ',');
    }
    return n;
}

void lv_obj_xml_bind_style_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * name = lv_xml_get_value_of(attrs, "name");
    if(name == NULL) {
        /*Silently ignore this issue.
         *The name set to NULL if there there was no default value when resolving params*/
        return;
    }
    lv_xml_style_t * xml_style = lv_xml_get_style_by_name(&state->scope, name);
    if(xml_style == NULL) {
        LV_LOG_WARN("`%s` style is not found", name);
        return;
    }
    const char * subject_str = lv_xml_get_value_of(attrs, "subject");

    if(subject_str == NULL) {
        LV_LOG_WARN("`subject` is missing in lv_obj bind_style");
        return;
    }
    else if(subject_str[0] == '\0') {
        /* Empty subject = intentional "no binding" (an optional subject left at
         * its empty default). Skip silently so the binding never installs and
         * clobbers a static style. */
        return;
    }

    lv_subject_t * subject = lv_xml_get_subject(&state->scope, subject_str);
    if(subject == NULL) {
        LV_LOG_WARN("Subject `%s` doesn't exist in lv_obj bind_style", subject_str);
        return;
    }

    const char * ref_value_str = lv_xml_get_value_of(attrs, "ref_value");
    if(ref_value_str == NULL) {
        LV_LOG_WARN("`ref_value` is missing in lv_obj bind_style");
        return;
    }

    int32_t ref_value = lv_xml_atoi(ref_value_str);

    const char * selector_str = lv_xml_get_value_of(attrs, "selector");
    lv_style_selector_t selector = lv_xml_style_selector_text_to_enum(selector_str);

    void * item = lv_xml_state_get_parent(state);

    /* `parts="main,indicator"` — apply same style to multiple parts in one
     * element. State bits from the existing `selector` attr are preserved.
     * Halves the line count for multi-part widgets (arc bg+indicator,
     * slider bg+indicator+knob, etc). */
    const char * parts_str = lv_xml_get_value_of(attrs, "parts");
    lv_style_selector_t parts[8];
    /* state bits live in the low 16 — preserve them across each part */
    size_t n_parts = lv_xml_parse_parts_attr(parts_str, selector & 0xFFFF, parts, 8);
    if(n_parts > 0) {
        for(size_t i = 0; i < n_parts; i++) {
            lv_obj_bind_style(item, &xml_style->style, parts[i], subject, ref_value);
        }
    } else {
        lv_obj_bind_style(item, &xml_style->style, selector, subject, ref_value);
    }
}

/* Comparison operators for bind_style_if_* */
typedef enum {
    BIND_STYLE_CMP_EQ,
    BIND_STYLE_CMP_NOT_EQ,
    BIND_STYLE_CMP_GT,
    BIND_STYLE_CMP_GE,
    BIND_STYLE_CMP_LT,
    BIND_STYLE_CMP_LE,
} bind_style_cmp_t;

typedef struct {
    const lv_style_t * style;
    lv_style_selector_t selector;
    int32_t value;
    bind_style_cmp_t cmp;
} bind_style_cmp_data_t;

static void bind_style_cmp_observer_cb(lv_observer_t * observer, lv_subject_t * subject)
{
    bind_style_cmp_data_t * p = observer->user_data;
    int32_t v = lv_subject_get_int(subject);
    bool match = false;
    switch(p->cmp) {
        case BIND_STYLE_CMP_EQ:     match = (v == p->value); break;
        case BIND_STYLE_CMP_NOT_EQ: match = (v != p->value); break;
        case BIND_STYLE_CMP_GT:     match = (v >  p->value); break;
        case BIND_STYLE_CMP_GE:     match = (v >= p->value); break;
        case BIND_STYLE_CMP_LT:     match = (v <  p->value); break;
        case BIND_STYLE_CMP_LE:     match = (v <= p->value); break;
    }
    /* Style is disabled when comparison does NOT match */
    lv_obj_style_set_disabled(observer->target, p->style, p->selector, !match);
}

void * lv_obj_xml_bind_style_cmp_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_bind_style_cmp_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * op = state->tag_name;

    /*If starts with "lv_obj-" skip that part*/
    if(op[0] == 'l') op += 7;

    bind_style_cmp_t cmp;
    if(lv_streq(op, "bind_style_if_eq")) cmp = BIND_STYLE_CMP_EQ;
    else if(lv_streq(op, "bind_style_if_not_eq")) cmp = BIND_STYLE_CMP_NOT_EQ;
    else if(lv_streq(op, "bind_style_if_gt")) cmp = BIND_STYLE_CMP_GT;
    else if(lv_streq(op, "bind_style_if_ge")) cmp = BIND_STYLE_CMP_GE;
    else if(lv_streq(op, "bind_style_if_lt")) cmp = BIND_STYLE_CMP_LT;
    else if(lv_streq(op, "bind_style_if_le")) cmp = BIND_STYLE_CMP_LE;
    else {
        LV_LOG_WARN("`%s` is not a known bind_style comparison", op);
        return;
    }

    const char * name = lv_xml_get_value_of(attrs, "name");
    if(name == NULL) {
        /*Silently ignore this issue.
         *The name set to NULL if there there was no default value when resolving params*/
        return;
    }

    lv_xml_style_t * xml_style = lv_xml_get_style_by_name(&state->scope, name);
    if(xml_style == NULL) {
        LV_LOG_WARN("`%s` style is not found", name);
        return;
    }

    const char * subject_str = lv_xml_get_value_of(attrs, "subject");
    if(subject_str == NULL) {
        LV_LOG_WARN("`subject` is missing in bind_style_if_*");
        return;
    }
    else if(subject_str[0] == '\0') {
        /* Empty subject = intentional "no binding" (an optional subject left at
         * its empty default). Skip silently so the binding never installs and
         * clobbers a static style. */
        return;
    }
    lv_subject_t * subject = lv_xml_get_subject(&state->scope, subject_str);
    if(subject == NULL) {
        LV_LOG_WARN("Subject `%s` doesn't exist in bind_style_if_*", subject_str);
        return;
    }

    const char * ref_value_str = lv_xml_get_value_of(attrs, "ref_value");
    if(ref_value_str == NULL) {
        LV_LOG_WARN("`ref_value` is missing in bind_style_if_*");
        return;
    }

    int32_t ref_value = lv_xml_atoi(ref_value_str);

    const char * selector_str = lv_xml_get_value_of(attrs, "selector");
    lv_style_selector_t selector = lv_xml_style_selector_text_to_enum(selector_str);

    void * item = lv_xml_state_get_parent(state);

    /* `parts="main,indicator"` — apply same style + observer to multiple
     * parts in one element. Each part gets its own observer because
     * lv_obj_style_set_disabled operates on (style, selector) pairs. */
    const char * parts_str = lv_xml_get_value_of(attrs, "parts");
    lv_style_selector_t parts[8];
    size_t n_parts = lv_xml_parse_parts_attr(parts_str, selector & 0xFFFF, parts, 8);

    size_t count = (n_parts > 0) ? n_parts : 1;
    for(size_t i = 0; i < count; i++) {
        lv_style_selector_t sel = (n_parts > 0) ? parts[i] : selector;

        /* Add the style (starts enabled, observer will immediately set correct state) */
        lv_obj_add_style(item, &xml_style->style, sel);

        bind_style_cmp_data_t * p = lv_malloc(sizeof(bind_style_cmp_data_t));
        LV_ASSERT_MALLOC(p);
        if(p == NULL) return;

        p->style = &xml_style->style;
        p->selector = sel;
        p->value = ref_value;
        p->cmp = cmp;

        /* A subject that refuses observers (not initialized, or deinitialized) leaves
         * nothing to toggle the style, so it is not left applied either. */
        lv_observer_t * obs = lv_subject_add_observer_obj(subject, bind_style_cmp_observer_cb, item, p);
        if(obs == NULL) {
            lv_obj_remove_style(item, &xml_style->style, sel);
            lv_free(p);
            continue;
        }
        obs->auto_free_user_data = 1;
    }
}

void * lv_obj_xml_bind_style_prop_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_bind_style_prop_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * prop_str = lv_xml_get_value_of(attrs, "prop");
    if(prop_str == NULL) {
        LV_LOG_WARN("`prop` is missing in lv_obj bind_style_prop");
        return;
    }
    lv_style_prop_t prop = lv_xml_style_prop_to_enum(prop_str);

    const char * subject_str = lv_xml_get_value_of(attrs, "subject");

    if(subject_str == NULL) {
        LV_LOG_WARN("`subject` is missing in lv_obj bind_style_prop");
        return;
    }

    lv_subject_t * subject = lv_xml_get_subject(&state->scope, subject_str);
    if(subject == NULL) {
        LV_LOG_WARN("Subject `%s` doesn't exist in lv_obj bind_style_prop", subject_str);
        return;
    }

    const char * selector_str = lv_xml_get_value_of(attrs, "selector");
    lv_style_selector_t selector = lv_xml_style_selector_text_to_enum(selector_str);

    void * item = lv_xml_state_get_parent(state);
    lv_observer_t * observer = lv_obj_bind_style_prop(item, prop, selector, subject);
    /*The subject owns a bound color: record it as an authored literal so bulk
     *recoloring leaves it alone. An inline token already recorded there stays:
     *it still follows a theme switch while the subject holds its value.*/
    if(observer && subject->type == LV_SUBJECT_TYPE_COLOR && !lv_xml_obj_has_authored_style(item, prop, selector)) {
        authored_style_note(item, prop, selector, NULL);
    }
}

/* The comparison a `bind_(flag|state)_if_<suffix>` tag asks for. `not_eq`, `lt`
 * and `le` are the other three inverted, so three operators cover all six. */
typedef struct {
    lv_xml_bind_target_t target;
    const lv_subject_t * subject; /*Its address only: the subject can die before the widget*/
    int32_t ref_value;
    uint8_t cmp;
    bool inv;
} bitfield_bind_ctx_t;

/** Decode a suffix into an operator and whether its result is negated. */
static bool bitfield_cmp_from_suffix(const char * suffix, bitfield_cmp_t * cmp, bool * inv)
{
    if(lv_streq(suffix, "eq")) { *cmp = BITFIELD_CMP_EQ; *inv = false; return true; }
    if(lv_streq(suffix, "not_eq")) { *cmp = BITFIELD_CMP_EQ; *inv = true; return true; }
    if(lv_streq(suffix, "gt")) { *cmp = BITFIELD_CMP_GT; *inv = false; return true; }
    if(lv_streq(suffix, "ge")) { *cmp = BITFIELD_CMP_GE; *inv = false; return true; }
    if(lv_streq(suffix, "lt")) { *cmp = BITFIELD_CMP_GE; *inv = true; return true; }  /*a < b == !(a >= b)*/
    if(lv_streq(suffix, "le")) { *cmp = BITFIELD_CMP_GT; *inv = true; return true; }  /*a <= b == !(a > b)*/
    return false;
}

static void bitfield_bind_observer_cb(lv_observer_t * observer, lv_subject_t * subject)
{
    bitfield_bind_ctx_t * c = (bitfield_bind_ctx_t *)lv_observer_get_user_data(observer);
    int32_t v = lv_subject_get_int(subject);

    bool res = false;
    switch(c->cmp) {
        case BITFIELD_CMP_EQ:
            res = v == c->ref_value;
            break;
        case BITFIELD_CMP_GT:
            res = v > c->ref_value;
            break;
        case BITFIELD_CMP_GE:
            res = v >= c->ref_value;
            break;
    }
    if(c->inv) res = !res;

    lv_xml_bind_target_set(&c->target, res);
}

static void free_bitfield_bind_ctx_cb(lv_event_t * e)
{
    lv_free(lv_event_get_user_data(e));
}

/**
 * Install a `subject <cmp> ref_value` binding over `bits` of `obj`'s state or
 * flag bitfield, composing with every other binding on the same bits.
 *
 * LVGL's own lv_obj_bind_state_if_* / lv_obj_bind_flag_if_* write those bits
 * directly, so a widget carrying two of them wears whichever subject notified
 * last and one reason to be disabled can cancel another. Routing the same
 * comparison through lv_xml_bind_compose makes the applied result the OR of
 * every binding on the bits, in any notify order.
 */
static void bind_bitfield_cmp(lv_obj_t * obj, lv_subject_t * subject, lv_xml_bind_kind_t kind,
                              uint32_t bits, int32_t ref_value, bitfield_cmp_t cmp, bool inv)
{
    if(subject->type != LV_SUBJECT_TYPE_INT) {
        LV_LOG_WARN("Incompatible subject type: %d", subject->type);
        return;
    }

    bitfield_bind_ctx_t * c = lv_malloc_zeroed(sizeof(bitfield_bind_ctx_t));
    LV_ASSERT_MALLOC(c);
    if(c == NULL) return;

    c->subject = subject;
    c->ref_value = ref_value;
    c->cmp = (uint8_t)cmp;
    c->inv = inv;

    /* Claim the share BEFORE the free hook so the group's own delete hook, which
     * owns the share, runs first and cannot read a freed context. */
    lv_xml_bind_target_init(&c->target, obj, kind, bits);
    lv_obj_add_event_cb(obj, free_bitfield_bind_ctx_cb, LV_EVENT_DELETE, c);

    /* Fires once here, so the widget is correct before the first notify. */
    lv_subject_add_observer_obj(subject, bitfield_bind_observer_cb, obj, c);
}

void * lv_obj_xml_bind_flag_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_bind_flag_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * op = state->tag_name;

    /*If starts with "lv_obj-" skip that part*/
    if(op[0] == 'l') op += 7;

    static const size_t prefix_len = sizeof("bind_flag_if_") - 1;
    bitfield_cmp_t cmp;
    bool inv;
    if(lv_strncmp(op, "bind_flag_if_", prefix_len) != 0
       || !bitfield_cmp_from_suffix(op + prefix_len, &cmp, &inv)) {
        LV_LOG_WARN("`%s` is not known", op);
        return;
    }

    const char * subject_str =  lv_xml_get_value_of(attrs, "subject");
    const char * flag_str =  lv_xml_get_value_of(attrs, "flag");
    const char * ref_value_str = lv_xml_get_value_of(attrs, "ref_value");

    if(subject_str == NULL) {
        LV_LOG_WARN("`subject` is missing in lv_obj bind_flag");
    }
    else if(subject_str[0] == '\0') {
        /* Empty subject = intentional "no binding" (an optional subject left at
         * its empty default). Skip silently so the binding never installs and
         * clobbers a static flag such as hidden="true". */
    }
    else if(flag_str == NULL) {
        LV_LOG_WARN("`flag` is missing in lv_obj bind_flag");
    }
    else if(ref_value_str == NULL) {
        LV_LOG_WARN("`ref_value` is missing in lv_obj bind_flag");
    }
    else {
        lv_subject_t * subject = lv_xml_get_subject(&state->scope, subject_str);
        if(subject == NULL) {
            LV_LOG_WARN("Subject `%s` doesn't exist in lv_obj bind_flag", subject_str);
        }
        else {
            lv_obj_flag_t flag = flag_to_enum(flag_str);
            int32_t ref_value = lv_xml_atoi(ref_value_str);
            lv_obj_t * item = lv_xml_state_get_item(state);
            bind_bitfield_cmp(item, subject, LV_XML_BIND_FLAG, flag, ref_value, cmp, inv);
        }
    }
}

/* Resolver shim: <bind_flag_if cond="..."> looks up subjects referenced by
 * the expression in the enclosing component's scope, same as every other
 * expression-consuming tag (see subject_expr_resolver in lv_xml_component.c). */
static lv_subject_t * cond_flag_scope_resolver(void * ctx, const char * name)
{
    return lv_xml_get_subject((lv_xml_component_scope_t *)ctx, name);
}

typedef struct {
    lv_xml_bind_target_t target;
    bool invert;
} cond_flag_ctx_t;

/* lv_xml_expr_bind callback: fires once immediately at bind and again on any
 * referenced-subject change. `value` is the freshly-evaluated cond result. */
static void cond_flag_cb(void * user_data, int32_t value)
{
    cond_flag_ctx_t * c = (cond_flag_ctx_t *)user_data;
    bool on = value != 0;
    if(c->invert) on = !on;
    lv_xml_bind_target_set(&c->target, on);
}

/* `lv_xml_expr_bind` owns and frees the compiled expression on `owner`
 * delete, but it does not own `user_data` -- free the ctx ourselves on the
 * same LV_EVENT_DELETE. */
static void free_cond_flag_ctx_cb(lv_event_t * e)
{
    cond_flag_ctx_t * c = (cond_flag_ctx_t *)lv_event_get_user_data(e);
    lv_free(c);
}

void * lv_obj_xml_bind_flag_if_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

/**
 * `<bind_flag_if cond="EXPR" flag="FLAGNAME" invert="true|false"/>`: reactive
 * flag binding driven by the expression evaluator instead of a single
 * subject/ref_value comparison. `flag` is added when `cond` is truthy and
 * removed when falsy; `invert="true"` flips that (apply when falsy) -- the
 * common case for `hidden` where the markup wants to express "show when
 * cond" rather than "hide when cond".
 */
void lv_obj_xml_bind_flag_if_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * cond = lv_xml_get_value_of(attrs, "cond");
    const char * flag_str = lv_xml_get_value_of(attrs, "flag");
    if(cond == NULL) {
        LV_LOG_WARN("`cond` is missing in bind_flag_if");
        return;
    }
    else if(cond[0] == '\0') {
        /* Empty cond = intentional "no binding" (an optional cond left at its
         * empty default). Skip silently so the binding never installs and
         * clobbers a static flag such as hidden="true" - the same contract the
         * empty-subject path of bind_flag_apply gives the subject form. */
        return;
    }
    if(flag_str == NULL) {
        LV_LOG_WARN("`flag` is missing in bind_flag_if");
        return;
    }

    lv_obj_flag_t flag = flag_to_enum(flag_str);
    lv_obj_t * item = lv_xml_state_get_parent(state);

    lv_xml_expr_t * expr = lv_xml_expr_compile(cond, cond_flag_scope_resolver, &state->scope);
    if(expr == NULL) {
        LV_LOG_WARN("bind_flag_if: failed to compile cond '%s'", cond);
        return;
    }

    cond_flag_ctx_t * c = lv_malloc(sizeof(cond_flag_ctx_t));
    LV_ASSERT_MALLOC(c);
    if(c == NULL) {
        lv_xml_expr_free(expr);
        return;
    }
    const char * invert_str = lv_xml_get_value_of(attrs, "invert");
    c->invert = invert_str && (lv_streq(invert_str, "true") || lv_streq(invert_str, "1"));

    /* Claim the share BEFORE the free hook so the group's own delete hook, which
     * owns the share, runs first and cannot read a freed context. */
    lv_xml_bind_target_init(&c->target, item, LV_XML_BIND_FLAG, flag);
    lv_obj_add_event_cb(item, free_cond_flag_ctx_cb, LV_EVENT_DELETE, c);

    lv_xml_expr_bind(expr, item, cond_flag_cb, c);
}

void * lv_obj_xml_bind_state_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_bind_state_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * op = state->tag_name;

    /*If starts with "lv_obj-" skip that part*/
    if(op[0] == 'l') op += 7;

    static const size_t prefix_len = sizeof("bind_state_if_") - 1;
    bitfield_cmp_t cmp;
    bool inv;
    if(lv_strncmp(op, "bind_state_if_", prefix_len) != 0
       || !bitfield_cmp_from_suffix(op + prefix_len, &cmp, &inv)) {
        LV_LOG_WARN("`%s` is not known", op);
        return;
    }

    const char * subject_str =  lv_xml_get_value_of(attrs, "subject");
    const char * state_str =  lv_xml_get_value_of(attrs, "state");
    const char * ref_value_str = lv_xml_get_value_of(attrs, "ref_value");

    if(subject_str == NULL) {
        LV_LOG_WARN("`subject` is missing in lv_obj state_flag");
    }
    else if(subject_str[0] == '\0') {
        /* Empty subject = intentional "no binding" (an optional subject left at
         * its empty default). Skip silently so the binding never installs and
         * clobbers a static state. */
    }
    else if(state_str == NULL) {
        LV_LOG_WARN("`state` is missing in lv_obj state_flag");
    }
    else if(ref_value_str == NULL) {
        LV_LOG_WARN("`ref_value` is missing in lv_obj state_flag");
    }
    else {
        lv_subject_t * subject = lv_xml_get_subject(&state->scope, subject_str);
        if(subject == NULL) {
            LV_LOG_WARN("Subject `%s` doesn't exist in bind_state", subject_str);
        }
        else {
            lv_state_t s = lv_xml_state_to_enum(state_str);
            int32_t ref_value = lv_xml_atoi(ref_value_str);
            lv_obj_t * item = lv_xml_state_get_item(state);
            bind_bitfield_cmp(item, subject, LV_XML_BIND_STATE, s, ref_value, cmp, inv);
        }
    }
}

typedef struct {
    lv_xml_bind_target_t target;
    const lv_xml_expr_t * expr; /*Freed with the widget, by lv_xml_expr_bind()'s delete hook*/
    bool invert;
} cond_state_ctx_t;

/* lv_xml_expr_bind callback: fires once immediately at bind and again on any
 * referenced-subject change. `value` is the freshly-evaluated cond result. */
static void cond_state_cb(void * user_data, int32_t value)
{
    cond_state_ctx_t * c = (cond_state_ctx_t *)user_data;
    bool on = value != 0;
    if(c->invert) on = !on;
    lv_xml_bind_target_set(&c->target, on);
}

/* `lv_xml_expr_bind` owns and frees the compiled expression on `owner`
 * delete, but it does not own `user_data` -- free the ctx ourselves on the
 * same LV_EVENT_DELETE. */
static void free_cond_state_ctx_cb(lv_event_t * e)
{
    cond_state_ctx_t * c = (cond_state_ctx_t *)lv_event_get_user_data(e);
    lv_free(c);
}

void * lv_obj_xml_bind_state_if_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

/**
 * `<bind_state_if cond="EXPR" state="STATENAME" invert="true|false"/>`:
 * reactive state binding driven by the expression evaluator instead of a
 * single subject/ref_value comparison. `state` is added when `cond` is
 * truthy and removed when falsy; `invert="true"` flips that.
 */
void lv_obj_xml_bind_state_if_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * cond = lv_xml_get_value_of(attrs, "cond");
    const char * state_str = lv_xml_get_value_of(attrs, "state");
    if(cond == NULL) {
        LV_LOG_WARN("`cond` is missing in bind_state_if");
        return;
    }
    if(state_str == NULL) {
        LV_LOG_WARN("`state` is missing in bind_state_if");
        return;
    }

    lv_state_t st = lv_xml_state_to_enum(state_str);
    lv_obj_t * item = lv_xml_state_get_parent(state);

    lv_xml_expr_t * expr = lv_xml_expr_compile(cond, cond_flag_scope_resolver, &state->scope);
    if(expr == NULL) {
        LV_LOG_WARN("bind_state_if: failed to compile cond '%s'", cond);
        return;
    }

    cond_state_ctx_t * c = lv_malloc(sizeof(cond_state_ctx_t));
    LV_ASSERT_MALLOC(c);
    if(c == NULL) {
        lv_xml_expr_free(expr);
        return;
    }
    const char * invert_str = lv_xml_get_value_of(attrs, "invert");
    c->invert = invert_str && (lv_streq(invert_str, "true") || lv_streq(invert_str, "1"));

    /* Claim the share BEFORE the free hook so the group's own delete hook, which
     * owns the share, runs first and cannot read a freed context. */
    lv_xml_bind_target_init(&c->target, item, LV_XML_BIND_STATE, st);
    lv_obj_add_event_cb(item, free_cond_state_ctx_cb, LV_EVENT_DELETE, c);

    /* A failed bind frees the expression, so the context names it only on success. */
    c->expr = NULL;
    if(lv_xml_expr_bind(expr, item, cond_state_cb, c) != NULL) c->expr = expr;
}

void lv_xml_obj_foreach_state_holder(lv_obj_t * obj, lv_state_t state, lv_xml_state_holder_cb_t cb,
                                     void * user_data)
{
    if(obj == NULL || cb == NULL) return;

    /* The delete hook that frees a binding's context is also where the object
     * keeps it, so the hooks are the list of bindings. */
    uint32_t count = lv_obj_get_event_count(obj);
    for(uint32_t i = 0; i < count; i++) {
        lv_event_dsc_t * dsc = lv_obj_get_event_dsc(obj, i);
        lv_event_cb_t hook = lv_event_dsc_get_cb(dsc);

        if(hook == free_bitfield_bind_ctx_cb) {
            const bitfield_bind_ctx_t * c = (const bitfield_bind_ctx_t *)lv_event_dsc_get_user_data(dsc);
            if(c->target.kind == LV_XML_BIND_STATE && (c->target.bits & state) &&
               lv_xml_bind_target_is_held(&c->target)) {
                cb(c->subject, user_data);
            }
        }
        else if(hook == free_cond_state_ctx_cb) {
            const cond_state_ctx_t * c = (const cond_state_ctx_t *)lv_event_dsc_get_user_data(dsc);
            if(c->expr == NULL || !(c->target.bits & state) || !lv_xml_bind_target_is_held(&c->target)) continue;
            size_t n = lv_xml_expr_subject_count(c->expr);
            for(size_t s = 0; s < n; s++) cb(lv_xml_expr_subject_at(c->expr, s), user_data);
        }
    }
}

typedef struct {
    lv_obj_t * obj;
    const lv_style_t * style;
    lv_style_selector_t selectors[8];
    size_t n_selectors;
    bool invert;
} cond_style_ctx_t;

/* lv_xml_expr_bind callback: fires once immediately at bind and again on any
 * referenced-subject change. `value` is the freshly-evaluated cond result. */
static void cond_style_cb(void * user_data, int32_t value)
{
    cond_style_ctx_t * c = (cond_style_ctx_t *)user_data;
    bool on = value != 0;
    if(c->invert) on = !on;
    for(size_t i = 0; i < c->n_selectors; i++) {
        lv_obj_style_set_disabled(c->obj, c->style, c->selectors[i], !on);
    }
}

/* `lv_xml_expr_bind` owns and frees the compiled expression on `owner`
 * delete, but it does not own `user_data` -- free the ctx ourselves on the
 * same LV_EVENT_DELETE. */
static void free_cond_style_ctx_cb(lv_event_t * e)
{
    cond_style_ctx_t * c = (cond_style_ctx_t *)lv_event_get_user_data(e);
    lv_free(c);
}

void * lv_obj_xml_bind_style_if_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

/**
 * `<bind_style_if cond="EXPR" name="STYLENAME" selector="..." parts="..."
 * invert="true|false"/>`: reactive style enable/disable driven by the
 * expression evaluator instead of a single subject/ref_value comparison,
 * matching `bind_style_cmp` semantics. The style is added (once) and then
 * enabled when `cond` is truthy, disabled when falsy; `invert="true"` flips
 * that. `parts="main,indicator"` applies the same enable/disable state to
 * multiple parts from a single compiled expression/observer.
 */
void lv_obj_xml_bind_style_if_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * cond = lv_xml_get_value_of(attrs, "cond");
    if(cond == NULL) {
        LV_LOG_WARN("`cond` is missing in bind_style_if");
        return;
    }

    const char * name = lv_xml_get_value_of(attrs, "name");
    if(name == NULL) {
        /*Silently ignore this issue.
         *The name set to NULL if there there was no default value when resolving params*/
        return;
    }

    lv_xml_style_t * xml_style = lv_xml_get_style_by_name(&state->scope, name);
    if(xml_style == NULL) {
        LV_LOG_WARN("`%s` style is not found", name);
        return;
    }

    const char * selector_str = lv_xml_get_value_of(attrs, "selector");
    lv_style_selector_t selector = lv_xml_style_selector_text_to_enum(selector_str);

    lv_obj_t * item = lv_xml_state_get_parent(state);

    /* `parts="main,indicator"` -- apply the same style + observer to multiple
     * parts in one element, mirroring bind_style_cmp. */
    const char * parts_str = lv_xml_get_value_of(attrs, "parts");
    lv_style_selector_t parts[8];
    size_t n_parts = lv_xml_parse_parts_attr(parts_str, selector & 0xFFFF, parts, 8);

    lv_xml_expr_t * expr = lv_xml_expr_compile(cond, cond_flag_scope_resolver, &state->scope);
    if(expr == NULL) {
        LV_LOG_WARN("bind_style_if: failed to compile cond '%s'", cond);
        return;
    }

    cond_style_ctx_t * c = lv_malloc(sizeof(cond_style_ctx_t));
    LV_ASSERT_MALLOC(c);
    if(c == NULL) {
        lv_xml_expr_free(expr);
        return;
    }
    c->obj = item;
    c->style = &xml_style->style;

    size_t count = (n_parts > 0) ? n_parts : 1;
    for(size_t i = 0; i < count; i++) {
        lv_style_selector_t sel = (n_parts > 0) ? parts[i] : selector;
        c->selectors[i] = sel;
        /* Add the style (starts enabled, observer will immediately set correct state) */
        lv_obj_add_style(item, &xml_style->style, sel);
    }
    c->n_selectors = count;

    const char * invert_str = lv_xml_get_value_of(attrs, "invert");
    c->invert = invert_str && (lv_streq(invert_str, "true") || lv_streq(invert_str, "1"));

    lv_xml_expr_bind(expr, item, cond_style_cb, c);
    lv_obj_add_event_cb(item, free_cond_style_ctx_cb, LV_EVENT_DELETE, c);
}

void * lv_obj_xml_screen_load_event_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_screen_load_event_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * screen_str = lv_xml_get_value_of(attrs, "screen");
    const char * duration_str = lv_xml_get_value_of(attrs, "duration");
    const char * delay_str = lv_xml_get_value_of(attrs, "delay");
    const char * anim_type_str = lv_xml_get_value_of(attrs, "anim_type");
    const char * trigger_str = lv_xml_get_value_of(attrs, "trigger");

    if(screen_str == NULL) {
        LV_LOG_WARN("`screen` is missing in <lv_obj-screen_load_event>");
        return;
    }

    if(duration_str == NULL) duration_str = "0";
    if(delay_str == NULL) delay_str = "0";
    if(anim_type_str == NULL) anim_type_str = "none";
    if(trigger_str == NULL) trigger_str = "clicked";

    lv_event_code_t trigger = lv_xml_trigger_text_to_enum_value(trigger_str);
    if(trigger == LV_EVENT_LAST)  {
        LV_LOG_WARN("Couldn't apply <screen_load_event> because `%s` trigger is invalid.", trigger_str);
        return;
    }

    int32_t duration = lv_xml_atoi(duration_str);
    int32_t delay = lv_xml_atoi(delay_str);
    lv_screen_load_anim_t anim_type = lv_xml_screen_load_anim_text_to_enum_value(anim_type_str);

    void * item = lv_xml_state_get_item(state);

    screen_load_anim_dsc_t * dsc = lv_malloc(sizeof(screen_load_anim_dsc_t));
    LV_ASSERT_MALLOC(dsc);
    lv_memzero(dsc, sizeof(screen_load_anim_dsc_t));
    dsc->anim_type = anim_type;
    dsc->duration = duration;
    dsc->delay = delay;
    dsc->screen_name = lv_strdup(screen_str);

    lv_obj_add_event_cb(item, screen_load_on_trigger_event_cb, trigger, dsc);
    lv_obj_add_event_cb(item, free_screen_create_user_data_on_delete_event_cb, LV_EVENT_DELETE, dsc);
}


void * lv_obj_xml_screen_create_event_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_screen_create_event_apply(lv_xml_parser_state_t * state, const char ** attrs)
{
    const char * screen_str = lv_xml_get_value_of(attrs, "screen");
    const char * duration_str = lv_xml_get_value_of(attrs, "duration");
    const char * delay_str = lv_xml_get_value_of(attrs, "delay");
    const char * anim_type_str = lv_xml_get_value_of(attrs, "anim_type");
    const char * trigger_str = lv_xml_get_value_of(attrs, "trigger");

    if(screen_str == NULL) {
        LV_LOG_WARN("`screen` is missing in <lv_obj-screen_load_event>");
        return;
    }

    if(duration_str == NULL) duration_str = "0";
    if(delay_str == NULL) delay_str = "0";
    if(anim_type_str == NULL) anim_type_str = "none";
    if(trigger_str == NULL) trigger_str = "clicked";

    lv_event_code_t trigger = lv_xml_trigger_text_to_enum_value(trigger_str);
    if(trigger == LV_EVENT_LAST)  {
        LV_LOG_WARN("Couldn't apply <screen_load_event> because `%s` trigger is invalid.", trigger_str);
        return;
    }

    int32_t duration = lv_xml_atoi(duration_str);
    int32_t delay = lv_xml_atoi(delay_str);
    lv_screen_load_anim_t anim_type = lv_xml_screen_load_anim_text_to_enum_value(anim_type_str);

    screen_load_anim_dsc_t * dsc = lv_malloc(sizeof(screen_load_anim_dsc_t));
    LV_ASSERT_MALLOC(dsc);
    lv_memzero(dsc, sizeof(screen_load_anim_dsc_t));
    dsc->anim_type = anim_type;
    dsc->duration = duration;
    dsc->delay = delay;
    dsc->screen_name = lv_strdup(screen_str);

    void * item = lv_xml_state_get_item(state);
    lv_obj_add_event_cb(item, screen_create_on_trigger_event_cb, trigger, dsc);
    lv_obj_add_event_cb(item, free_screen_create_user_data_on_delete_event_cb, LV_EVENT_DELETE, dsc);
}

void * lv_obj_xml_play_timeline_event_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    LV_UNUSED(attrs);
    void * item = lv_xml_state_get_parent(state);
    return item;
}

void lv_obj_xml_play_timeline_event_apply(lv_xml_parser_state_t * state, const char ** attrs)
{

    if(state->view == NULL) {
        /*Shouldn't happen*/
        LV_LOG_WARN("view is not set, can't add the event");
        return;
    }

    const char * target_str = lv_xml_get_value_of(attrs, "target");
    const char * delay_str = lv_xml_get_value_of(attrs, "delay");
    const char * trigger_str = lv_xml_get_value_of(attrs, "trigger");
    const char * timeline_str = lv_xml_get_value_of(attrs, "timeline");
    const char * reverse_str = lv_xml_get_value_of(attrs, "reverse");

    if(target_str == NULL) {
        LV_LOG_WARN("`target` is missing in <lv_obj-play_animation_event>");
        return;
    }

    if(timeline_str == NULL) {
        LV_LOG_WARN("`timeline` is missing in <lv_obj-play_animation_event>");
        return;
    }

    if(delay_str == NULL) delay_str = "0";
    if(trigger_str == NULL) trigger_str = "clicked";
    if(reverse_str == NULL) reverse_str = "false";

    lv_event_code_t trigger = lv_xml_trigger_text_to_enum_value(trigger_str);
    if(trigger == LV_EVENT_LAST)  {
        LV_LOG_WARN("Couldn't apply <screen_load_event> because `%s` trigger is invalid.", trigger_str);
        return;
    }

    play_anim_dsc_t * dsc = lv_malloc(sizeof(play_anim_dsc_t));
    LV_ASSERT_MALLOC(dsc);
    lv_memzero(dsc, sizeof(play_anim_dsc_t));
    dsc->target_name = lv_strdup(target_str);
    dsc->timeline_name = lv_strdup(timeline_str);
    dsc->delay = lv_xml_atoi(delay_str);
    dsc->reverse = lv_xml_to_bool(reverse_str);
    dsc->base_obj = state->view;

    void * item = lv_xml_state_get_item(state);
    lv_obj_add_event_cb(item, play_anim_on_trigger_event_cb, trigger, dsc);
    lv_obj_add_event_cb(item, free_play_anim_user_data_on_delete_event_cb, LV_EVENT_DELETE, dsc);
}

/**********************
 *   STATIC FUNCTIONS
 **********************/

/*Never runs: its presence on an object is the key_nav_start mark*/
static void key_nav_start_marker_cb(lv_event_t * e)
{
    LV_UNUSED(e);
}

static lv_obj_flag_t flag_to_enum(const char * txt)
{
    if(lv_streq("hidden", txt)) return LV_OBJ_FLAG_HIDDEN;
    if(lv_streq("clickable", txt)) return LV_OBJ_FLAG_CLICKABLE;
    if(lv_streq("click_focusable", txt)) return LV_OBJ_FLAG_CLICK_FOCUSABLE;
    if(lv_streq("checkable", txt)) return LV_OBJ_FLAG_CHECKABLE;
    if(lv_streq("scrollable", txt)) return LV_OBJ_FLAG_SCROLLABLE;
    if(lv_streq("scroll_elastic", txt)) return LV_OBJ_FLAG_SCROLL_ELASTIC;
    if(lv_streq("scroll_momentum", txt)) return LV_OBJ_FLAG_SCROLL_MOMENTUM;
    if(lv_streq("scroll_one", txt)) return LV_OBJ_FLAG_SCROLL_ONE;
    if(lv_streq("scroll_chain_hor", txt)) return LV_OBJ_FLAG_SCROLL_CHAIN_HOR;
    if(lv_streq("scroll_chain_ver", txt)) return LV_OBJ_FLAG_SCROLL_CHAIN_VER;
    if(lv_streq("scroll_chain", txt)) return LV_OBJ_FLAG_SCROLL_CHAIN;
    if(lv_streq("scroll_on_focus", txt)) return LV_OBJ_FLAG_SCROLL_ON_FOCUS;
    if(lv_streq("scroll_with_arrow", txt)) return LV_OBJ_FLAG_SCROLL_WITH_ARROW;
    if(lv_streq("snappable", txt)) return LV_OBJ_FLAG_SNAPPABLE;
    if(lv_streq("press_lock", txt)) return LV_OBJ_FLAG_PRESS_LOCK;
    if(lv_streq("event_bubble", txt)) return LV_OBJ_FLAG_EVENT_BUBBLE;
    if(lv_streq("event_trickle", txt)) return LV_OBJ_FLAG_EVENT_TRICKLE;
    if(lv_streq("state_trickle", txt)) return LV_OBJ_FLAG_STATE_TRICKLE;
    if(lv_streq("gesture_bubble", txt)) return LV_OBJ_FLAG_GESTURE_BUBBLE;
    if(lv_streq("adv_hittest", txt)) return LV_OBJ_FLAG_ADV_HITTEST;
    if(lv_streq("ignore_layout", txt)) return LV_OBJ_FLAG_IGNORE_LAYOUT;
    if(lv_streq("floating", txt)) return LV_OBJ_FLAG_FLOATING;
    if(lv_streq("send_draw_task_events", txt)) return LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS;
    if(lv_streq("overflow_visible", txt)) return LV_OBJ_FLAG_OVERFLOW_VISIBLE;
    if(lv_streq("flex_in_new_track", txt)) return LV_OBJ_FLAG_FLEX_IN_NEW_TRACK;
    if(lv_streq("layout_1", txt)) return LV_OBJ_FLAG_LAYOUT_1;
    if(lv_streq("layout_2", txt)) return LV_OBJ_FLAG_LAYOUT_2;
    if(lv_streq("widget_1", txt)) return LV_OBJ_FLAG_WIDGET_1;
    if(lv_streq("widget_2", txt)) return LV_OBJ_FLAG_WIDGET_2;
    if(lv_streq("user_1", txt)) return LV_OBJ_FLAG_USER_1;
    if(lv_streq("user_2", txt)) return LV_OBJ_FLAG_USER_2;

    LV_LOG_WARN("%s is an unknown value for flag", txt);
    return 0; /*Return 0 in lack of a better option. */
}


/* Returns false for a name that is not a style property, so the caller can
 * report it through the unknown-attribute check like any other typo. */
static bool apply_styles(lv_xml_parser_state_t * state, lv_obj_t * obj, const char * name, const char * value)
{
    /* The selector separator is '-'. A ':' leaves the whole name unmatched, so
     * `style_bg_color:checked` would otherwise vanish on every widget, including
     * the application widgets the unknown-attribute check never arms for. */
    if(strchr(name, ':') != NULL) {
        LV_LOG_WARN("`%s` is ignored: style selectors follow '-', not ':' (e.g. style_bg_color-checked)", name);
        return true;
    }

    char name_local[512];
    lv_strlcpy(name_local, name, sizeof(name_local));

    lv_style_selector_t selector;
    const char * prop_name = lv_xml_style_string_process(name_local, &selector);

    SET_STYLE_IF(width, lv_xml_to_size(value));
    else SET_STYLE_IF(min_width, lv_xml_to_size(value));
    else SET_STYLE_IF(max_width, lv_xml_to_size(value));
    else SET_STYLE_IF(height, lv_xml_to_size(value));
    else SET_STYLE_IF(min_height, lv_xml_to_size(value));
    else SET_STYLE_IF(max_height, lv_xml_to_size(value));
    else SET_STYLE_IF(length, lv_xml_to_size(value));
    else SET_STYLE_IF(radius, lv_xml_to_size(value));
    else SET_STYLE_IF(radial_offset, lv_xml_atoi(value));
    else SET_STYLE_IF(align, lv_xml_align_to_enum(value));

    else SET_STYLE_IF(pad_left, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_right, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_top, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_bottom, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_hor, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_ver, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_all, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_row, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_column, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_gap, lv_xml_atoi(value));
    else SET_STYLE_IF(pad_radial, lv_xml_atoi(value));

    else SET_STYLE_IF(margin_left, lv_xml_atoi(value));
    else SET_STYLE_IF(margin_right, lv_xml_atoi(value));
    else SET_STYLE_IF(margin_top, lv_xml_atoi(value));
    else SET_STYLE_IF(margin_bottom, lv_xml_atoi(value));
    else SET_STYLE_IF(margin_hor, lv_xml_atoi(value));
    else SET_STYLE_IF(margin_ver, lv_xml_atoi(value));
    else SET_STYLE_IF(margin_all, lv_xml_atoi(value));

    else SET_STYLE_IF(base_dir, lv_xml_base_dir_to_enum(value));
    else SET_STYLE_IF(clip_corner, lv_xml_to_bool(value));

    else SET_STYLE_IF(bg_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(bg_color, lv_xml_to_color(value));
    else SET_STYLE_IF(bg_grad_dir, lv_xml_grad_dir_to_enum(value));
    else SET_STYLE_IF(bg_grad_color, lv_xml_to_color(value));
    else SET_STYLE_IF(bg_main_stop, lv_xml_atoi(value));
    else SET_STYLE_IF(bg_grad_stop, lv_xml_atoi(value));
    else SET_STYLE_IF(bg_main_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(bg_grad_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(bg_grad, lv_xml_component_get_grad(&state->scope, value));

    else SET_STYLE_IF(bg_image_src, lv_xml_get_image(&state->scope, value));
    else SET_STYLE_IF(bg_image_tiled, lv_xml_to_bool(value));
    else SET_STYLE_IF(bg_image_recolor, lv_xml_to_color(value));
    else SET_STYLE_IF(bg_image_recolor_opa, lv_xml_to_opa(value));

    else SET_STYLE_IF(border_color, lv_xml_to_color(value));
    else SET_STYLE_IF(border_width, lv_xml_atoi(value));
    else SET_STYLE_IF(border_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(border_side, lv_xml_border_side_to_enum(value));
    else SET_STYLE_IF(border_post, lv_xml_to_bool(value));

    else SET_STYLE_IF(outline_color, lv_xml_to_color(value));
    else SET_STYLE_IF(outline_width, lv_xml_atoi(value));
    else SET_STYLE_IF(outline_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(outline_pad, lv_xml_atoi(value));

    else SET_STYLE_IF(shadow_width, lv_xml_atoi(value));
    else SET_STYLE_IF(shadow_color, lv_xml_to_color(value));
    else SET_STYLE_IF(shadow_offset_x, lv_xml_atoi(value));
    else SET_STYLE_IF(shadow_offset_y, lv_xml_atoi(value));
    else SET_STYLE_IF(shadow_spread, lv_xml_atoi(value));
    else SET_STYLE_IF(shadow_opa, lv_xml_to_opa(value));

    else SET_STYLE_IF(text_color, lv_xml_to_color(value));
    else SET_STYLE_IF(text_font, lv_xml_get_font(&state->scope, value));
    else SET_STYLE_IF(text_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(text_align, lv_xml_text_align_to_enum(value));
    else SET_STYLE_IF(text_letter_space, lv_xml_atoi(value));
    else SET_STYLE_IF(text_line_space, lv_xml_atoi(value));
    else SET_STYLE_IF(text_decor, lv_xml_text_decor_to_enum(value));
    else SET_STYLE_IF(text_leading_trim, lv_xml_text_leading_trim_to_enum(value));

    else SET_STYLE_IF(image_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(image_recolor, lv_xml_to_color(value));
    else SET_STYLE_IF(image_recolor_opa, lv_xml_to_opa(value));

    else SET_STYLE_IF(line_color, lv_xml_to_color(value));
    else SET_STYLE_IF(line_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(line_width, lv_xml_atoi(value));
    else SET_STYLE_IF(line_dash_width, lv_xml_atoi(value));
    else SET_STYLE_IF(line_dash_gap, lv_xml_atoi(value));
    else SET_STYLE_IF(line_rounded, lv_xml_to_bool(value));

    else SET_STYLE_IF(arc_color, lv_xml_to_color(value));
    else SET_STYLE_IF(arc_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(arc_width, lv_xml_atoi(value));
    else SET_STYLE_IF(arc_rounded, lv_xml_to_bool(value));
    else SET_STYLE_IF(arc_image_src, lv_xml_get_image(&state->scope, value));

    else SET_STYLE_IF(opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(opa_layered, lv_xml_to_opa(value));
    else SET_STYLE_IF(color_filter_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(anim_duration, lv_xml_atoi(value));
    else SET_STYLE_IF(blend_mode, lv_xml_blend_mode_to_enum(value));
    else SET_STYLE_IF(transform_width, lv_xml_atoi(value));
    else SET_STYLE_IF(transform_height, lv_xml_atoi(value));
    else SET_STYLE_IF(translate_x, lv_xml_to_size(value));
    else SET_STYLE_IF(translate_y, lv_xml_to_size(value));
    else SET_STYLE_IF(translate_radial, lv_xml_atoi(value));
    else SET_STYLE_IF(transform_scale_x, lv_xml_atoi(value));
    else SET_STYLE_IF(transform_scale_y, lv_xml_atoi(value));
    else SET_STYLE_IF(transform_rotation, lv_xml_atoi(value));
    else SET_STYLE_IF(transform_pivot_x, lv_xml_to_size(value));
    else SET_STYLE_IF(transform_pivot_y, lv_xml_to_size(value));
    else SET_STYLE_IF(transform_skew_x, lv_xml_atoi(value));
    else SET_STYLE_IF(transform_skew_y, lv_xml_atoi(value));
    else SET_STYLE_IF(bitmap_mask_src, lv_xml_get_image(&state->scope, value));
    else SET_STYLE_IF(rotary_sensitivity, lv_xml_atoi(value));
    else SET_STYLE_IF(recolor, lv_xml_to_color(value));
    else SET_STYLE_IF(recolor_opa, lv_xml_to_opa(value));
    else SET_STYLE_IF(blur_radius, lv_xml_atoi(value));
    else SET_STYLE_IF(blur_backdrop, lv_xml_to_bool(value));
    else SET_STYLE_IF(blur_quality, lv_xml_blur_quality_to_enum(value));

    else SET_STYLE_IF(layout, lv_xml_layout_to_enum(value));

    else SET_STYLE_IF(flex_flow, lv_xml_flex_flow_to_enum(value));
    else SET_STYLE_IF(flex_grow, lv_xml_atoi(value));
    else SET_STYLE_IF(flex_main_place, lv_xml_flex_align_to_enum(value));
    else SET_STYLE_IF(flex_cross_place, lv_xml_flex_align_to_enum(value));
    else SET_STYLE_IF(flex_track_place, lv_xml_flex_align_to_enum(value));

    else SET_STYLE_IF(grid_column_align, lv_xml_grid_align_to_enum(value));
    else SET_STYLE_IF(grid_row_align, lv_xml_grid_align_to_enum(value));
    else SET_STYLE_IF(grid_cell_column_pos, lv_xml_atoi(value));
    else SET_STYLE_IF(grid_cell_column_span, lv_xml_atoi(value));
    else SET_STYLE_IF(grid_cell_x_align, lv_xml_grid_align_to_enum(value));
    else SET_STYLE_IF(grid_cell_row_pos, lv_xml_atoi(value));
    else SET_STYLE_IF(grid_cell_row_span, lv_xml_atoi(value));
    else SET_STYLE_IF(grid_cell_y_align, lv_xml_grid_align_to_enum(value));
    else if(lv_streq(prop_name, "style_grid_column_dsc_array") ||
            lv_streq(prop_name, "style_grid_row_dsc_array")) {

        uint32_t item_cnt = 0;
        uint32_t i;
        for(i = 0; value[i] != '\0'; i++) {
            if(value[i] == ' ') item_cnt++;
        }

        int32_t * dsc_array = lv_malloc((item_cnt + 2) * sizeof(int32_t)); /*+2 for LV_GRID_TEMPLATE_LAST*/

        char * value_buf = (char *)value;
        item_cnt = 0;
        const char * sub_value = lv_xml_split_str(&value_buf, ' ');
        while(sub_value) {
            if(sub_value[0] == 'f' && sub_value[1] == 'r') {
                dsc_array[item_cnt] = LV_GRID_FR(lv_xml_atoi(sub_value + 3)); /*+3 to skip "fr("*/
            }
            else {
                dsc_array[item_cnt] = lv_xml_atoi(sub_value);
            }

            item_cnt++;
            sub_value = lv_xml_split_str(&value_buf, ' ');
        }

        dsc_array[item_cnt] = LV_GRID_TEMPLATE_LAST;

        lv_obj_add_event_cb(obj, lv_event_free_user_data_cb, LV_EVENT_DELETE, dsc_array);

        if(lv_streq(prop_name, "style_grid_column_dsc_array")) {
            lv_obj_set_style_grid_column_dsc_array(obj, dsc_array, selector);
        }
        else {
            lv_obj_set_style_grid_row_dsc_array(obj, dsc_array, selector);
        }
    }
    else return false;

    size_t prop_len = lv_strlen(prop_name);
    if(prop_len > 5 && lv_memcmp(prop_name + prop_len - 5, "color", 5) == 0) {
        token_style_note(state, obj, prop_name, selector, value);
    }

    return true;
}

/*======================
 *   Token styles
 *=====================*/

static void token_style_delete_event_cb(lv_event_t * e)
{
    token_style_record_t * rec = lv_event_get_user_data(e);
    for(uint32_t i = 0; i < rec->count; i++) lv_free(rec->entries[i].const_name);
    lv_free(rec->entries);
    lv_free(rec);
}

/** The record lives as the user_data of its own LV_EVENT_DELETE callback, so it
 *  is found on the object and freed with it; there is no registry. */
static token_style_record_t * token_style_find(lv_obj_t * obj)
{
    uint32_t count = lv_obj_get_event_count(obj);
    for(uint32_t i = 0; i < count; i++) {
        lv_event_dsc_t * dsc = lv_obj_get_event_dsc(obj, i);
        if(lv_event_dsc_get_cb(dsc) == token_style_delete_event_cb) return lv_event_dsc_get_user_data(dsc);
    }
    return NULL;
}

static token_style_entry_t * token_style_entry(token_style_record_t * rec, lv_style_prop_t prop,
                                               lv_style_selector_t selector)
{
    if(rec == NULL) return NULL;
    for(uint32_t i = 0; i < rec->count; i++) {
        if(rec->entries[i].prop == prop && rec->entries[i].selector == selector) return &rec->entries[i];
    }
    return NULL;
}

/** Record the color apply_styles just wrote as authored: a global `#const`
 *  with its name, anything else as a literal. The latest inline write of a
 *  prop+selector replaces the entry. */
static void token_style_note(lv_xml_parser_state_t * state, lv_obj_t * obj, const char * prop_name,
                             lv_style_selector_t selector, const char * value)
{
    const char * const_name = NULL;
    for(uint8_t i = 0; state && i < state->token_count; i++) {
        if(state->token_values[i] == value) {
            const_name = state->token_names[i];
            break;
        }
    }

    lv_style_prop_t prop = lv_xml_style_prop_to_enum(prop_name + 6);
    if(prop == LV_STYLE_PROP_INV) return;
    authored_style_note(obj, prop, selector, const_name);
}

/** Record the local color `obj` now holds for prop+selector as authored, under
 *  `const_name` (NULL: a literal, which a token reapply never rewrites). */
static void authored_style_note(lv_obj_t * obj, lv_style_prop_t prop, lv_style_selector_t selector,
                                const char * const_name)
{
    token_style_record_t * rec = token_style_find(obj);
    token_style_entry_t * entry = token_style_entry(rec, prop, selector);

    lv_style_value_t applied;
    if(lv_obj_get_local_style_prop(obj, prop, &applied, selector) != LV_STYLE_RES_FOUND) return;

    char * name_copy = NULL;
    if(const_name) {
        name_copy = lv_strdup(const_name);
        if(name_copy == NULL) return;
    }

    if(rec == NULL) {
        rec = lv_malloc_zeroed(sizeof(token_style_record_t));
        if(rec == NULL) {
            lv_free(name_copy);
            return;
        }
        lv_obj_add_event_cb(obj, token_style_delete_event_cb, LV_EVENT_DELETE, rec);
    }

    if(entry == NULL) {
        token_style_entry_t * grown = lv_realloc(rec->entries, (rec->count + 1) * sizeof(token_style_entry_t));
        if(grown == NULL) {
            lv_free(name_copy);
            return;
        }
        rec->entries = grown;
        entry = &rec->entries[rec->count++];
        entry->prop = prop;
        entry->selector = selector;
        entry->const_name = NULL;
    }
    lv_free(entry->const_name);
    entry->const_name = name_copy;
    entry->last_applied = applied.color;
}

void lv_xml_set_key_nav_start(lv_obj_t * obj, bool start)
{
    if(obj == NULL || lv_xml_is_key_nav_start(obj) == start) return;
    if(start) lv_obj_add_event_cb(obj, key_nav_start_marker_cb, (lv_event_code_t)lv_xml_event_key_nav_start, NULL);
    else lv_obj_remove_event_cb(obj, key_nav_start_marker_cb);
}

bool lv_xml_is_key_nav_start(lv_obj_t * obj)
{
    if(obj == NULL) return false;
    uint32_t n = lv_obj_get_event_count(obj);
    for(uint32_t i = 0; i < n; i++) {
        if(lv_event_dsc_get_cb(lv_obj_get_event_dsc(obj, i)) == key_nav_start_marker_cb) return true;
    }
    return false;
}

bool lv_xml_obj_has_authored_style(lv_obj_t * obj, lv_style_prop_t prop, lv_style_selector_t selector)
{
    if(obj == NULL) return false;
    return token_style_entry(token_style_find(obj), prop, selector) != NULL;
}

static lv_obj_tree_walk_res_t token_style_reapply_cb(lv_obj_t * obj, void * user_data)
{
    LV_UNUSED(user_data);
    token_style_record_t * rec = token_style_find(obj);
    if(rec == NULL) return LV_OBJ_TREE_WALK_NEXT;

    for(uint32_t i = 0; i < rec->count; i++) {
        token_style_entry_t * e = &rec->entries[i];
        if(e->const_name == NULL) continue; /*a literal*/
        /*A color C++ wrote since (an error state, a selection highlight) is not ours to replace.*/
        lv_style_value_t current;
        if(lv_obj_get_local_style_prop(obj, e->prop, &current, e->selector) != LV_STYLE_RES_FOUND) continue;
        if(!lv_color_eq(current.color, e->last_applied)) continue;

        const char * value = lv_xml_get_const_silent(NULL, e->const_name);
        if(value == NULL) continue;
        lv_style_value_t next = { .color = lv_xml_to_color(value) };
        if(lv_color_eq(next.color, e->last_applied)) continue;

        lv_obj_set_local_style_prop(obj, e->prop, next, e->selector);
        e->last_applied = next.color;
    }
    return LV_OBJ_TREE_WALK_NEXT;
}

void lv_xml_reapply_token_styles(lv_obj_t * root)
{
    if(root == NULL) return;
    lv_obj_tree_walk(root, token_style_reapply_cb, NULL);
}


static void screen_create_on_trigger_event_cb(lv_event_t * e)
{
    screen_load_anim_dsc_t * dsc = lv_event_get_user_data(e);
    LV_ASSERT_NULL(dsc);

    lv_obj_t * screen = lv_xml_create(NULL, dsc->screen_name, NULL);
    if(screen == NULL) {
        LV_LOG_WARN("Couldn't create screen `%s`", dsc->screen_name);
        return;
    }
    lv_screen_load_anim(screen, dsc->anim_type, dsc->duration, dsc->delay, false);
    lv_obj_add_event_cb(screen, delete_on_screen_unloaded_event_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
    lv_obj_add_event_cb(screen, free_screen_create_user_data_on_delete_event_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}

static void screen_load_on_trigger_event_cb(lv_event_t * e)
{
    screen_load_anim_dsc_t * dsc = lv_event_get_user_data(e);
    LV_ASSERT_NULL(dsc);

    lv_obj_t * screen = lv_display_get_screen_by_name(lv_display_get_default(), dsc->screen_name);
    if(screen == NULL) {
        LV_LOG_WARN("No screen is found with `%s` name", dsc->screen_name);
        return;
    }

    lv_screen_load_anim(screen, dsc->anim_type, dsc->duration, dsc->delay, false);
}

static void delete_on_screen_unloaded_event_cb(lv_event_t * e)
{
    lv_obj_delete(lv_event_get_target_obj(e));
}

static void free_screen_create_user_data_on_delete_event_cb(lv_event_t * e)
{
    screen_load_anim_dsc_t * dsc = lv_event_get_user_data(e);
    lv_free((void *)dsc->screen_name);
    lv_free(dsc);
}

static void play_anim_on_trigger_event_cb(lv_event_t * e)
{
    play_anim_dsc_t * dsc = lv_event_get_user_data(e);
    LV_ASSERT_NULL(dsc);

    lv_obj_t * target;

    if(lv_streq(dsc->target_name, "self")) {
        target = dsc->base_obj;
    }
    else {
        target = lv_obj_find_by_name(dsc->base_obj, dsc->target_name);
    }

    if(target == NULL) {
        LV_LOG_WARN("No target widget is found with `%s` name", dsc->target_name);
        return;
    }

    lv_anim_timeline_t * timeline = NULL;
    lv_anim_timeline_t ** timeline_array = NULL;
    lv_obj_send_event(target, lv_event_xml_store_timeline, &timeline_array);
    if(timeline_array == NULL) {
        LV_LOG_WARN("No time lines are stored in `%s`", dsc->target_name);
        return;
    }

    uint32_t i;
    for(i = 0; timeline_array[i]; i++) {
        const char * name = lv_anim_timeline_get_user_data(timeline_array[i]);
        if(lv_streq(name, dsc->timeline_name)) {
            timeline = timeline_array[i];
            break;
        }
    }

    if(timeline == NULL) {
        LV_LOG_WARN("No timeline is found for `%s` with `%s` name", dsc->target_name, dsc->timeline_name);
        return;
    }

    /*Reset the progress only if the animation was finished*/
    uint16_t progress = lv_anim_timeline_get_progress(timeline);
    if(dsc->reverse) {
        if(progress == 0) {
            lv_anim_timeline_set_progress(timeline, LV_ANIM_TIMELINE_PROGRESS_MAX);
        }

        if(lv_anim_timeline_get_progress(timeline) == LV_ANIM_TIMELINE_PROGRESS_MAX) {
            lv_anim_timeline_set_delay(timeline, dsc->delay);
        }

        lv_anim_timeline_set_reverse(timeline, true);
    }
    else {
        if(progress == LV_ANIM_TIMELINE_PROGRESS_MAX) {
            lv_anim_timeline_set_progress(timeline, 0);
        }

        if(lv_anim_timeline_get_progress(timeline) == 0) {
            lv_anim_timeline_set_delay(timeline, dsc->delay);
        }

        lv_anim_timeline_set_reverse(timeline, false);
    }

    lv_anim_timeline_start(timeline);

}

static void free_play_anim_user_data_on_delete_event_cb(lv_event_t * e)
{
    play_anim_dsc_t * dsc = lv_event_get_user_data(e);
    lv_free((void *)dsc->target_name);
    lv_free((void *)dsc->timeline_name);
    lv_free(dsc);
}

#endif /* LV_USE_XML */
