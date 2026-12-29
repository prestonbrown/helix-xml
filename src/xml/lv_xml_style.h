/**
 * @file lv_xml_style.h
 *
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2025 LVGL Kft
 * SPDX-FileCopyrightText: 2026 356C LLC
 */

#ifndef LV_XML_STYLE_H
#define LV_XML_STYLE_H

#ifdef __cplusplus
extern "C" {
#endif

/*********************
 *      INCLUDES
 *********************/
#include <lvgl.h>
#include "lv_xml_types.h"

#if LV_USE_XML

/**********************
 *      TYPEDEFS
 **********************/

/** Reads a length style property's text into the style's value. */
typedef int32_t (*lv_xml_length_parser_t)(const char * txt);

/** A style color or length property set from a global `#const`, kept so the
 *  style can follow a const change (lv_xml_reapply_style_tokens). */
typedef struct {
    lv_style_prop_t prop;
    lv_xml_length_parser_t parse_length; /**< the length's parser; NULL for a color */
    char * const_name;
} lv_xml_style_token_t;

typedef struct _lv_xml_style_t {
    const char * name;
    const char * long_name;
    lv_style_t style;
    /* Engine-owned transition. LVGL stores only a pointer in the style, and
     * lv_style_reset() does not follow it, so the record owns both allocations.
     * trans_authored_time is the pre-scale duration: scaling reads it rather
     * than the live value, so repeated scaling does not compound. */
    lv_style_transition_dsc_t * trans_dsc;
    lv_style_prop_t * trans_props;
    uint32_t trans_authored_time;
    lv_xml_style_token_t * tokens;
    uint32_t token_cnt;
} lv_xml_style_t;

/**********************
 * GLOBAL PROTOTYPES
 **********************/

/**
 * Add a style to `ctx` and set the style properties from `attrs`
 * @param scope     add styles here. (Constants should be already added as style properties might use them)
 * @param attrs     list of attribute names and values
 */
lv_result_t lv_xml_register_style(lv_xml_component_scope_t * scope, const char ** attrs);

/**
 * Decompose a string like `"style1:pressed:checked:knob"` to style name and selector
 * @param txt           the input string
 * @param selector      store the selectors here
 * @return              the style name or `NULL` on any error
 */
const char * lv_xml_style_string_process(char * txt, lv_style_selector_t * selector);

/**
 * Free the `#const` records of a style (its lv_style_t is left as it is).
 * @param xs    the style; NULL does nothing
 */
void lv_xml_style_tokens_clear(lv_xml_style_t * xs);

/**
 * Free the grid column and row lists a style owns and drop both properties.
 * @param xs    the style; NULL does nothing
 */
void lv_xml_style_grid_dsc_clear(lv_xml_style_t * xs);

/**
 * The parser a length style property's text is read with, at registration and
 * when lv_xml_reapply_style_tokens() re-reads a const: lv_xml_to_size for the
 * sizes that take `content` or `N%`, lv_xml_atoi for every other length.
 * @param prop_name a style property name, e.g. "width" or "pad_top"
 */
lv_xml_length_parser_t lv_xml_style_length_parser(const char * prop_name);

/**
 * Find a style by name which was added by `lv_xml_register_style`
 * @param scope     the default context to search in
 * @param name      the name of the style. Can start with a component name prefix (e.g. `my_button.blue`) to overwrite the ctx
 * @return          the style structure
 */
lv_xml_style_t * lv_xml_get_style_by_name(lv_xml_component_scope_t * scope, const char * name);

/**
 * Get a gradient descriptor defined for a component
 * @param scope component context where the gradient should be found
 * @param name  name of the gradient
 * @return      a gradient descriptor
 */
lv_grad_dsc_t * lv_xml_component_get_grad(lv_xml_component_scope_t * scope, const char * name);

/**
 * Drop the style's transition, freeing the engine-owned descriptor and its
 * property array. Safe on a style that has none.
 */
void lv_xml_style_transition_clear(lv_xml_style_t * xs);

/**
 * Scale every declared transition duration. 256 runs them as authored, 0
 * disables motion. Applies to descriptors already registered and to any
 * registered afterwards.
 * @param scale_256     the scale, as a fixed-point fraction of 256 (256 = 1.0)
 */
void lv_xml_set_transition_scale(uint32_t scale_256);

/**
 * Get the scale set by `lv_xml_set_transition_scale()`. 256 by default.
 * @return              the current scale, as a fixed-point fraction of 256
 */
uint32_t lv_xml_get_transition_scale(void);

/**********************
 *      MACROS
 **********************/

#endif /* LV_USE_XML */

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif /*LV_XML_STYLE_H*/
