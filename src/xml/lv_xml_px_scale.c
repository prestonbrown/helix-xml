/**
 * @file lv_xml_px_scale.c
 *
 * SPDX-License-Identifier: MIT
 */

/*********************
 *      INCLUDES
 *********************/
#include "lv_xml_px_scale.h"

#include <lvgl.h>

/*********************
 *      DEFINES
 *********************/

/** A length at or above this is a "round as possible" sentinel (a pill radius
 *  of 9999, LV_RADIUS_CIRCLE), not a size to grow. */
#define PX_SENTINEL_MIN 9999

/**********************
 *  STATIC VARIABLES
 **********************/

static lv_xml_px_scale_cb_t px_scale_cb;

/** Every style property that holds a pixel length, named as a `<style>`
 *  element writes it. An element writes the same names with a `style_` prefix.
 *  Everything else the style parser takes is not a length and is never scaled:
 *  opacities, gradient stops (0-255), durations, transform scales (256 = 1x),
 *  angles, skews, flex-grow factors, grid cell positions and spans, enums,
 *  fonts and colors. */
static const char * const length_style_props[] = {
    "x", "y",
    "width", "min_width", "max_width",
    "height", "min_height", "max_height",
    "length", "radius", "radial_offset",
    "pad_all", "pad_hor", "pad_ver", "pad_top", "pad_bottom", "pad_left", "pad_right",
    "pad_row", "pad_column", "pad_gap", "pad_radial",
    "margin_all", "margin_hor", "margin_ver", "margin_top", "margin_bottom", "margin_left",
    "margin_right",
    "border_width", "outline_width", "outline_pad",
    "shadow_width", "shadow_offset_x", "shadow_offset_y", "shadow_spread",
    "text_letter_space", "text_line_space",
    "line_width", "line_dash_width", "line_dash_gap", "arc_width",
    "transform_width", "transform_height",
    "translate_x", "translate_y", "translate_radial",
    "transform_pivot_x", "transform_pivot_y",
    "blur_radius",
};

/** Element attributes that are lengths without a `style_` prefix: the object's
 *  own position and size, and how far past its edges it takes a touch. */
static const char * const length_obj_attrs[] = {
    "width", "height", "x", "y", "ext_click_area",
};

/**********************
 *  STATIC FUNCTIONS
 **********************/

static bool name_in(const char * name, size_t len, const char * const * table, size_t count)
{
    for(size_t i = 0; i < count; i++) {
        if(lv_strlen(table[i]) == len && lv_memcmp(table[i], name, len) == 0) return true;
    }
    return false;
}

/**********************
 *   GLOBAL FUNCTIONS
 **********************/

void lv_xml_set_px_scale(lv_xml_px_scale_cb_t cb)
{
    px_scale_cb = cb;
}

bool lv_xml_px_scale_active(void)
{
    return px_scale_cb != NULL;
}

bool lv_xml_style_prop_is_length(const char * prop_name)
{
    if(prop_name == NULL) return false;
    return name_in(prop_name, lv_strlen(prop_name), length_style_props,
                   sizeof(length_style_props) / sizeof(length_style_props[0]));
}

bool lv_xml_attr_is_length(const char * attr_name)
{
    if(attr_name == NULL) return false;
    if(lv_strncmp(attr_name, "style_", 6) == 0) {
        const char * prop = attr_name + 6;
        /*`style_pad_all-pressed`: the selector suffix does not change the meaning.*/
        const char * dash = lv_strchr(prop, '-');
        size_t len = dash ? (size_t)(dash - prop) : lv_strlen(prop);
        return name_in(prop, len, length_style_props,
                       sizeof(length_style_props) / sizeof(length_style_props[0]));
    }
    return name_in(attr_name, lv_strlen(attr_name), length_obj_attrs,
                   sizeof(length_obj_attrs) / sizeof(length_obj_attrs[0]));
}

const char * lv_xml_scale_px_literal(const char * value, char * buf, size_t buf_size)
{
    if(px_scale_cb == NULL || value == NULL || buf == NULL || buf_size < 12) return value;

    /*A bare integer, optionally negative, and nothing else: "50%", "content",
     *"#name", "$prop" and "12px" are left as written.*/
    const char * p = value;
    bool negative = false;
    if(*p == '-') {
        negative = true;
        p++;
    }
    if(*p < '0' || *p > '9') return value;
    int64_t magnitude = 0;
    for(; *p; p++) {
        if(*p < '0' || *p > '9') return value;
        magnitude = magnitude * 10 + (*p - '0');
        if(magnitude >= PX_SENTINEL_MIN) return value;
    }
    if(magnitude == 0) return value;

    int32_t authored = (int32_t)(negative ? -magnitude : magnitude);
    int32_t scaled = px_scale_cb(authored);
    if(scaled == authored) return value;
    lv_snprintf(buf, buf_size, "%d", (int)scaled);
    return buf;
}
