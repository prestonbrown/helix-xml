/**
 * @file test_px_scale.c
 *
 * lv_xml_set_px_scale(): literal lengths scale as XML is parsed.
 *
 * The contract has two halves, and both are pinned. The table: which attributes
 * are lengths (sizes, padding, radius, borders) and which are numbers that must
 * never scale (opacities, flex-grow, transform scales, angles). The parse path:
 * a literal on an element, in a <style>, and as a prop default scales exactly
 * once, while a `#const` and a value passed through a `$prop` are left alone.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <string.h>

#include "helpers/helix_test_env.h"
#include "helpers/helix_test_pump.h"
#include "helpers/xml_assert.h"

#include "xml/lv_xml_px_scale.h"

/** One and a half times, rounded half away from zero. */
static int32_t scale_one_and_a_half(int32_t px)
{
    return px >= 0 ? (px * 3 + 1) / 2 : -((-px * 3 + 1) / 2);
}

void setUp(void)
{
    helix_test_env_setup();
}

void tearDown(void)
{
    lv_xml_set_px_scale(NULL);
    helix_test_env_teardown();
}

/*===========================================================================
 * The table
 *==========================================================================*/

static void test_lengths_are_named_by_attribute(void)
{
    static const char * const lengths[] = {
        "width", "height", "x", "y", "ext_click_area", "style_width", "style_max_height", "style_pad_all",
        "style_pad_gap", "style_pad_left-pressed", "style_margin_bottom", "style_radius",
        "style_border_width", "style_outline_pad", "style_shadow_spread", "style_translate_x",
        "style_line_dash_gap", "style_arc_width-indicator", "style_text_line_space",
    };
    for(size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
        TEST_ASSERT_TRUE_MESSAGE(lv_xml_attr_is_length(lengths[i]), lengths[i]);
    }
}

static void test_numbers_that_are_not_lengths_are_not_in_the_table(void)
{
    static const char * const others[] = {
        "style_bg_opa", "style_opa", "style_text_opa", "style_flex_grow", "style_transform_scale_x",
        "style_transform_rotation", "style_transform_skew_x", "style_bg_main_stop",
        "style_anim_duration", "style_grid_cell_row_span", "style_text_font", "style_bg_color",
        "radius", "flex_grow", "value", "size", "style_", "",
    };
    for(size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        TEST_ASSERT_FALSE_MESSAGE(lv_xml_attr_is_length(others[i]), others[i]);
    }
    TEST_ASSERT_FALSE(lv_xml_attr_is_length(NULL));
}

static void test_a_style_element_names_props_without_the_prefix(void)
{
    TEST_ASSERT_TRUE(lv_xml_style_prop_is_length("pad_all"));
    TEST_ASSERT_TRUE(lv_xml_style_prop_is_length("border_width"));
    TEST_ASSERT_FALSE(lv_xml_style_prop_is_length("bg_opa"));
    TEST_ASSERT_FALSE(lv_xml_style_prop_is_length("style_pad_all"));
}

/*===========================================================================
 * A literal
 *==========================================================================*/

static void test_only_a_plain_nonzero_number_scales(void)
{
    char buf[16];
    lv_xml_set_px_scale(scale_one_and_a_half);
    TEST_ASSERT_EQUAL_STRING("360", lv_xml_scale_px_literal("240", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("-15", lv_xml_scale_px_literal("-10", buf, sizeof(buf)));
    static const char * const kept[] = {"0", "9999", "32767", "50%", "content", "#c", "$p", "1px", "-", ""};
    for(size_t i = 0; i < sizeof(kept) / sizeof(kept[0]); i++) {
        TEST_ASSERT_EQUAL_STRING_MESSAGE(kept[i], lv_xml_scale_px_literal(kept[i], buf, sizeof(buf)), kept[i]);
    }
}

static void test_no_scale_leaves_every_literal_as_written(void)
{
    char buf[16];
    TEST_ASSERT_EQUAL_STRING("240", lv_xml_scale_px_literal("240", buf, sizeof(buf)));
}

/*===========================================================================
 * The parse path
 *==========================================================================*/

static const char * const CHILD_XML =
    "<component>"
    "  <api><prop name=\"side\" type=\"string\" default=\"24\"/></api>"
    "  <view extends=\"lv_obj\" width=\"$side\" height=\"$side\"/>"
    "</component>";

/*Forwards its own prop to px_child's, so a number written on it is a length too.*/
static const char * const WRAP_XML =
    "<component>"
    "  <api><prop name=\"w\" type=\"string\" default=\"10\"/></api>"
    "  <view extends=\"lv_obj\" width=\"content\" height=\"content\">"
    "    <px_child name=\"inner\" side=\"$w\"/>"
    "  </view>"
    "</component>";

static const char * const PARENT_XML =
    "<component>"
    "  <consts><px name=\"c\" value=\"20\"/></consts>"
    "  <styles><style name=\"s\" pad_left=\"10\" bg_opa=\"100\"/></styles>"
    "  <view extends=\"lv_obj\" width=\"400\" height=\"300\">"
    "    <lv_obj name=\"lit\" width=\"240\" style_pad_right=\"12\" style_pad_top=\"#c\""
    "            style_bg_opa=\"200\" style_radius=\"9999\">"
    "      <style name=\"s\"/>"
    "    </lv_obj>"
    "    <px_child name=\"defaulted\"/>"
    "    <px_child name=\"passed\" side=\"#c\"/>"
    "    <px_child name=\"written\" side=\"40\"/>"
    "    <px_wrap name=\"wrapped\" w=\"40\"/>"
    "  </view>"
    "</component>";

static void test_each_literal_scales_once_and_consts_not_at_all(void)
{
    /*A <style> is built when its component registers, so the scale is set first.*/
    lv_xml_set_px_scale(scale_one_and_a_half);
    ASSERT_XML_REGISTERS("px_child", CHILD_XML);
    ASSERT_XML_REGISTERS("px_wrap", WRAP_XML);
    ASSERT_XML_REGISTERS("px_parent", PARENT_XML);
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "px_parent", NULL);
    lv_xml_set_px_scale(NULL);
    helix_test_pump(30);
    lv_obj_update_layout(root);

    lv_obj_t * lit = ASSERT_NAMED(root, "lit");
    TEST_ASSERT_EQUAL_INT32(360, lv_obj_get_width(lit));
    TEST_ASSERT_EQUAL_INT32(18, lv_obj_get_style_pad_right(lit, LV_PART_MAIN));
    /*The engine never scales a const: that is the app's to do.*/
    TEST_ASSERT_EQUAL_INT32(20, lv_obj_get_style_pad_top(lit, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_INT32(200, lv_obj_get_style_bg_opa(lit, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_INT32(9999, lv_obj_get_style_radius(lit, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_INT32(15, lv_obj_get_style_pad_left(lit, LV_PART_MAIN));

    TEST_ASSERT_EQUAL_INT32(36, lv_obj_get_width(ASSERT_NAMED(root, "defaulted")));
    TEST_ASSERT_EQUAL_INT32(20, lv_obj_get_width(ASSERT_NAMED(root, "passed")));
    /*A number written into a prop the view uses as a length scales once, on
     *both axes, and so does one forwarded through another component's prop.*/
    lv_obj_t * written = ASSERT_NAMED(root, "written");
    TEST_ASSERT_EQUAL_INT32(60, lv_obj_get_width(written));
    TEST_ASSERT_EQUAL_INT32(60, lv_obj_get_height(written));
    TEST_ASSERT_EQUAL_INT32(60, lv_obj_get_height(ASSERT_NAMED(ASSERT_NAMED(root, "wrapped"), "inner")));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_lengths_are_named_by_attribute);
    RUN_TEST(test_numbers_that_are_not_lengths_are_not_in_the_table);
    RUN_TEST(test_a_style_element_names_props_without_the_prefix);
    RUN_TEST(test_only_a_plain_nonzero_number_scales);
    RUN_TEST(test_no_scale_leaves_every_literal_as_written);
    RUN_TEST(test_each_literal_scales_once_and_consts_not_at_all);
    return UNITY_END();
}
