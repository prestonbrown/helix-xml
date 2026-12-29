/**
 * @file test_style.c
 *
 * src/xml/lv_xml_style.c, exercised through XML rather than through the
 * converters.
 *
 * The converter layer (`lv_xml_style_prop_to_enum`, `lv_xml_style_selector_text_to_enum`,
 * ...) already has exhaustive coverage in tests/cases/test_base_types.c. What is
 * NOT covered anywhere is the file that stitches those converters into the
 * dialect: registering a `<style>` into a component scope, resolving it back by
 * name (with and without a `component.` prefix, with and without a fallback to
 * `globals`), and getting the resulting `lv_style_t` onto the right PART and the
 * right STATE of a real widget. Every assertion below reads a style property the
 * XML under test declared - never a measured size, never a font metric.
 *
 * ---------------------------------------------------------------------------
 * THE CASCADE, which is the trap this file exists for
 *
 * An inline `style_*` attribute (`style_radius="9"`) becomes an LVGL *local*
 * style, and lv_obj_add_style()/lv_obj_bind_style() insert normal styles AFTER
 * every local one in obj->styles[]. The property lookup returns the first hit,
 * so the inline attribute always wins over a `<style>` or a `<bind_style>` that
 * sets the same property - regardless of which one the XML mentions first. Two
 * tests below pin that in both directions, because the usual way people try to
 * "fix" a style that isn't taking effect is to add an inline attribute, and the
 * usual way people are then surprised is by trying to override that attribute
 * from a style later.
 * ---------------------------------------------------------------------------
 *
 * NOT TESTED, DELIBERATELY
 *
 *  - lv_xml_component_get_grad(NULL, name). It dereferences `scope` with no
 *    guard (LV_LL_READ(&scope->gradient_ll, ...)), so a NULL scope is a crash,
 *    not a return value. lv_xml_get_style_by_name() DOES guard, and that guard
 *    is tested.
 *  - a `style` reference whose component-name prefix is >= 256 characters. The
 *    over-long path is a plain early return, but the test would have to hold a
 *    260-byte literal for no additional information.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <string.h>

#include "helpers/helix_log_capture.h"
#include "helpers/helix_test_env.h"
#include "helpers/helix_test_subject.h"
#include "helpers/helix_test_pump.h"
#include "helpers/xml_assert.h"

#include "xml/lv_xml_base_types.h"
#include "xml/lv_xml_component_private.h"
#include "xml/lv_xml_parser.h"
#include "xml/lv_xml_style.h"

/*---------------------------------------------------------------------------
 * Unity fixture
 *--------------------------------------------------------------------------*/

void setUp(void)
{
    helix_test_env_setup();
}

void tearDown(void)
{
    helix_test_env_teardown();

    /* Unity runs tearDown() in its own TEST_PROTECT() frame even after a
     * failing assertion aborts the test body via longjmp, so this is the one
     * place a scale change is guaranteed to be undone regardless of where a
     * test stopped. Without it, a test that changes the global scale and
     * fails before restoring it leaks that scale into every test after. */
    lv_xml_set_transition_scale(256);
}

/*---------------------------------------------------------------------------
 * Local assertions
 *--------------------------------------------------------------------------*/

/** ASSERT_STYLE_INT's colour sibling. `expected` is 0xRRGGBB; alpha is masked. */
#define ASSERT_STYLE_COLOR(obj, prop, part, expected)                                    \
    do {                                                                                 \
        lv_obj_t * hx_o_ = (lv_obj_t *)(obj);                                            \
        TEST_ASSERT_NOT_NULL_MESSAGE(hx_o_, "ASSERT_STYLE_COLOR on a NULL object");      \
        lv_style_value_t hx_v_ = lv_obj_get_style_prop(hx_o_, (part), (prop));           \
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(                                                 \
            (uint32_t)(expected), lv_color_to_u32(hx_v_.color) & 0x00FFFFFFu,            \
            helix_xml_assert_msgf("wrong %s on \"%s\" (part %s)",                        \
                                  #prop, helix_xml_assert_name_of(hx_o_), #part));       \
    } while(0)

/** Assert an integer style property is NOT the given value. */
#define ASSERT_STYLE_INT_NOT(obj, prop, part, unexpected)                                \
    do {                                                                                 \
        lv_obj_t * hx_o_ = (lv_obj_t *)(obj);                                            \
        TEST_ASSERT_NOT_NULL_MESSAGE(hx_o_, "ASSERT_STYLE_INT_NOT on a NULL object");    \
        lv_style_value_t hx_v_ = lv_obj_get_style_prop(hx_o_, (part), (prop));           \
        TEST_ASSERT_TRUE_MESSAGE(                                                        \
            (int32_t)(unexpected) != (int32_t)hx_v_.num,                                 \
            helix_xml_assert_msgf("%s on \"%s\" (part %s) leaked the value %d",          \
                                  #prop, helix_xml_assert_name_of(hx_o_), #part,         \
                                  (int)(int32_t)(unexpected)));                          \
    } while(0)

/** Read an integer property straight out of a registered lv_xml_style_t. */
static int32_t style_prop_num(const lv_xml_style_t * xs, lv_style_prop_t prop)
{
    lv_style_value_t v;
    lv_style_res_t res = lv_style_get_prop((lv_style_t *)&xs->style, prop, &v);
    TEST_ASSERT_EQUAL_INT_MESSAGE(LV_STYLE_RES_FOUND, (int)res,
                                  "the property is not present in the registered style at all");
    return v.num;
}

static bool style_has_prop(const lv_xml_style_t * xs, lv_style_prop_t prop)
{
    /* A style holding no properties has none to find. Asking LVGL anyway
     * offsets its NULL property array by zero, which UBSan rejects. */
    if(xs->style.prop_cnt == 0) return false;

    lv_style_value_t v;
    return lv_style_get_prop((lv_style_t *)&xs->style, prop, &v) == LV_STYLE_RES_FOUND;
}

/** Read a pointer-valued property straight out of a registered lv_xml_style_t. */
static const void * style_prop_ptr(const lv_xml_style_t * xs, lv_style_prop_t prop)
{
    lv_style_value_t v;
    lv_style_res_t res = lv_style_get_prop((lv_style_t *)&xs->style, prop, &v);
    TEST_ASSERT_EQUAL_INT_MESSAGE(LV_STYLE_RES_FOUND, (int)res,
                                  "the property is not present in the registered style at all");
    return v.ptr;
}

/*---------------------------------------------------------------------------
 * Fixtures
 *
 * The numbers are deliberately odd (37, 41, 23, 11, 19...) so that a value the
 * default theme happens to supply can never be mistaken for a value the XML set.
 *--------------------------------------------------------------------------*/

/* A style declared in a <styles> block, applied by a <style name=".."/> child. */
static const char * STYLE_BASIC_XML =
    "<component>"
    "  <styles>"
    "    <style name=\"boxy\" radius=\"37\" pad_all=\"11\" border_width=\"5\"/>"
    "  </styles>"
    "  <view extends=\"lv_obj\" name=\"basic_root\">"
    "    <lv_obj name=\"styled\">"
    "      <style name=\"boxy\"/>"
    "    </lv_obj>"
    "    <lv_obj name=\"bare\"/>"
    "  </view>"
    "</component>";

/*===========================================================================
 * <styles> -> <style name="..."/> -> the object
 *==========================================================================*/

/**
 * The whole point of the file in one test: a style declared inside `<styles>`
 * must reach the object that references it, with the values the XML wrote, and
 * must NOT reach a sibling that does not reference it.
 */
static void test_style_from_a_styles_block_lands_on_the_referencing_widget(void)
{
    ASSERT_XML_REGISTERS("style_basic", STYLE_BASIC_XML);

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_basic", NULL);
    helix_test_pump(30);

    lv_obj_t * styled = ASSERT_NAMED(root, "styled");
    lv_obj_t * bare   = ASSERT_NAMED(root, "bare");

    ASSERT_STYLE_INT(styled, LV_STYLE_RADIUS, LV_PART_MAIN, 37);
    ASSERT_STYLE_INT(styled, LV_STYLE_BORDER_WIDTH, LV_PART_MAIN, 5);
    /* pad_all is one attribute that fans out to four properties. */
    ASSERT_STYLE_INT(styled, LV_STYLE_PAD_LEFT, LV_PART_MAIN, 11);
    ASSERT_STYLE_INT(styled, LV_STYLE_PAD_RIGHT, LV_PART_MAIN, 11);
    ASSERT_STYLE_INT(styled, LV_STYLE_PAD_TOP, LV_PART_MAIN, 11);
    ASSERT_STYLE_INT(styled, LV_STYLE_PAD_BOTTOM, LV_PART_MAIN, 11);

    /* A sibling that never named the style must be untouched by it. */
    ASSERT_STYLE_INT_NOT(bare, LV_STYLE_RADIUS, LV_PART_MAIN, 37);
    ASSERT_STYLE_INT_NOT(bare, LV_STYLE_BORDER_WIDTH, LV_PART_MAIN, 5);
    ASSERT_STYLE_INT_NOT(bare, LV_STYLE_PAD_LEFT, LV_PART_MAIN, 11);
}

/*===========================================================================
 * lv_xml_get_style_by_name
 *==========================================================================*/

static void test_get_style_by_name_resolves_plain_and_component_qualified_names(void)
{
    ASSERT_XML_REGISTERS("style_basic", STYLE_BASIC_XML);

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_basic");
    TEST_ASSERT_NOT_NULL(scope);

    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "boxy");
    TEST_ASSERT_NOT_NULL_MESSAGE(s, "a style registered in this scope must resolve by its plain name");
    TEST_ASSERT_EQUAL_STRING("boxy", s->name);
    /* long_name is "<scope>.<style>" and is what makes cross-component
     * references addressable at all. */
    TEST_ASSERT_EQUAL_STRING("style_basic.boxy", s->long_name);
    TEST_ASSERT_EQUAL_INT32(37, style_prop_num(s, LV_STYLE_RADIUS));
    TEST_ASSERT_EQUAL_INT32(5, style_prop_num(s, LV_STYLE_BORDER_WIDTH));

    /* The dotted form must reach the same record from an UNRELATED scope -
     * that is the only way one component can borrow another's style. */
    ASSERT_XML_REGISTERS("style_other",
                         "<component><view extends=\"lv_obj\" name=\"other_root\"/></component>");
    lv_xml_component_scope_t * other = lv_xml_component_get_scope("style_other");
    TEST_ASSERT_NOT_NULL(other);

    TEST_ASSERT_NULL_MESSAGE(lv_xml_get_style_by_name(other, "boxy"),
                             "an unqualified name must NOT leak across component scopes");
    TEST_ASSERT_EQUAL_PTR_MESSAGE(s, lv_xml_get_style_by_name(other, "style_basic.boxy"),
                                  "the `component.style` form must resolve to the same record");
}

static void test_get_style_by_name_warns_and_returns_null_for_unknown_names(void)
{
    ASSERT_XML_REGISTERS("style_basic", STYLE_BASIC_XML);
    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_basic");
    TEST_ASSERT_NOT_NULL(scope);

    log_capture_start();
    TEST_ASSERT_NULL(lv_xml_get_style_by_name(scope, "no_such_style"));
    log_capture_stop();
    TEST_ASSERT_TRUE_MESSAGE(log_contains("No style found with no_such_style name"),
                             "an unresolvable style name must be reported - NULL alone is silent");

    /* An unknown component prefix is a different failure and gets its own line
     * before the generic one, because "the component is missing" and "the
     * component exists but has no such style" need different fixes. */
    log_capture_start();
    TEST_ASSERT_NULL(lv_xml_get_style_by_name(scope, "no_such_component.boxy"));
    log_capture_stop();
    TEST_ASSERT_TRUE(log_contains("'no_such_component' component or widget is not found"));
    TEST_ASSERT_TRUE(log_contains("No style found with no_such_component.boxy name"));

    /* NULL scope is guarded: it means "look in globals", which here is empty. */
    log_capture_start();
    TEST_ASSERT_NULL_MESSAGE(lv_xml_get_style_by_name(NULL, "boxy"),
                             "a NULL scope must fall back to globals, not to the last-used scope");
    log_capture_stop();
    TEST_ASSERT_TRUE(log_contains("No style found with boxy name"));
}

/**
 * A style that is not in the component's own scope must still be found if
 * `globals` has one by that name. This is how a shared design-token style is
 * reachable from every component without a prefix.
 */
static void test_get_style_by_name_falls_back_to_the_globals_scope(void)
{
    ASSERT_XML_REGISTERS("globals",
                         "<globals>"
                         "  <styles>"
                         "    <style name=\"shared\" radius=\"29\"/>"
                         "  </styles>"
                         "</globals>");

    ASSERT_XML_REGISTERS("style_consumer",
                         "<component>"
                         "  <view extends=\"lv_obj\" name=\"consumer_root\">"
                         "    <lv_obj name=\"borrower\">"
                         "      <style name=\"shared\"/>"
                         "    </lv_obj>"
                         "  </view>"
                         "</component>");

    lv_xml_component_scope_t * consumer = lv_xml_component_get_scope("style_consumer");
    TEST_ASSERT_NOT_NULL(consumer);

    lv_xml_style_t * s = lv_xml_get_style_by_name(consumer, "shared");
    TEST_ASSERT_NOT_NULL_MESSAGE(s, "a globals style must be reachable from a component scope");
    TEST_ASSERT_EQUAL_STRING("globals.shared", s->long_name);
    TEST_ASSERT_EQUAL_INT32(29, style_prop_num(s, LV_STYLE_RADIUS));

    /* And it must actually be applied when the component is instantiated. */
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_consumer", NULL);
    helix_test_pump(30);
    ASSERT_STYLE_INT(ASSERT_NAMED(root, "borrower"), LV_STYLE_RADIUS, LV_PART_MAIN, 29);
}

/*===========================================================================
 * lv_xml_style_string_process
 *==========================================================================*/

/**
 * The splitter behind every inline `style_*-state-part` attribute name. It
 * mutates its input in place, so every case needs its own writable array.
 */
static void test_style_string_process_splits_the_name_from_state_and_part_tokens(void)
{
    lv_style_selector_t sel = 0xDEAD;

    char plain[] = "style_radius";
    TEST_ASSERT_EQUAL_STRING("style_radius", lv_xml_style_string_process(plain, &sel));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, sel, "no '-' token means the default state and the main part");

    char state_only[] = "style_bg_color-pressed";
    sel = 0xDEAD;
    TEST_ASSERT_EQUAL_STRING("style_bg_color", lv_xml_style_string_process(state_only, &sel));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)LV_STATE_PRESSED, (uint32_t)sel);

    char part_only[] = "style_bg_color-knob";
    sel = 0xDEAD;
    TEST_ASSERT_EQUAL_STRING("style_bg_color", lv_xml_style_string_process(part_only, &sel));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)LV_PART_KNOB, (uint32_t)sel);

    /* States and parts share one token stream and are OR'd together, in any
     * order and in any number. */
    char both[] = "style_bg_color-pressed-knob";
    sel = 0;
    TEST_ASSERT_EQUAL_STRING("style_bg_color", lv_xml_style_string_process(both, &sel));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(LV_STATE_PRESSED | LV_PART_KNOB), (uint32_t)sel);

    char reversed[] = "style_bg_color-knob-pressed";
    sel = 0;
    TEST_ASSERT_EQUAL_STRING("style_bg_color", lv_xml_style_string_process(reversed, &sel));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(LV_STATE_PRESSED | LV_PART_KNOB), (uint32_t)sel);

    char two_states[] = "style_radius-checked-disabled";
    sel = 0;
    TEST_ASSERT_EQUAL_STRING("style_radius", lv_xml_style_string_process(two_states, &sel));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(LV_STATE_CHECKED | LV_STATE_DISABLED), (uint32_t)sel);

    /* The selector out-param is always written, even when nothing is parsed -
     * callers pass an uninitialised local. */
    char trailing[] = "style_radius-";
    sel = 0xDEAD;
    TEST_ASSERT_EQUAL_STRING("style_radius", lv_xml_style_string_process(trailing, &sel));
    TEST_ASSERT_EQUAL_UINT32(0, sel);
}

/**
 * A misspelled state/part token in an inline style attribute name
 * (`style_radius-presed`) is reported.
 *
 * lv_xml_style_string_process() used to OR lv_xml_style_state_to_enum() and
 * lv_xml_style_part_to_enum() together; BOTH return 0 for an unrecognised
 * string without logging, so the selector collapsed to
 * LV_STATE_DEFAULT|LV_PART_MAIN and the property was applied unconditionally
 * instead of only in the intended state, with nothing said. The other selector
 * path, lv_xml_style_selector_text_to_enum() (the `selector="..."` attribute),
 * always warned on exactly the same input. Both now go through the one
 * resolver, lv_xml_style_selector_token_to_enum(), which distinguishes
 * "unknown" from "known, value 0".
 *
 * The selector still collapses to 0 - the return semantics stay lenient, only
 * the silence is fixed.
 */
static void test_style_string_process_reports_an_unknown_selector_token(void)
{
    lv_style_selector_t sel = 0xDEAD;

    log_capture_start();
    char typo[] = "style_radius-presed";
    TEST_ASSERT_EQUAL_STRING("style_radius", lv_xml_style_string_process(typo, &sel));
    log_capture_stop();

    TEST_ASSERT_EQUAL_UINT32_MESSAGE(
        0, sel, "an unknown token must not contribute any selector bits");
    TEST_ASSERT_TRUE_MESSAGE(log_contains("presed is an unknown token in style selector"),
                             "a misspelled state/part token was swallowed silently");

    /* The `selector=` path reports it in the same words. Same typo, same answer. */
    log_capture_start();
    TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)lv_xml_style_selector_text_to_enum("presed"));
    log_capture_stop();
    TEST_ASSERT_TRUE_MESSAGE(log_contains("presed is an unknown token in style selector"),
                             "the selector= attribute path must keep reporting unknown tokens");
}

/**
 * The trap in the fix: LV_STATE_DEFAULT and LV_PART_MAIN are both 0, so a
 * naive "the enum came back 0, must be a typo" check would warn about the two
 * most common tokens in the dialect. Neither `default` nor `main` may produce a
 * diagnostic, on either path.
 */
static void test_the_zero_valued_tokens_default_and_main_do_not_warn(void)
{
    lv_style_selector_t sel;

    log_capture_start();
    char def[] = "style_radius-default";
    TEST_ASSERT_EQUAL_STRING("style_radius", lv_xml_style_string_process(def, &sel));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)LV_STATE_DEFAULT, (uint32_t)sel);

    char main_part[] = "style_radius-main";
    TEST_ASSERT_EQUAL_STRING("style_radius", lv_xml_style_string_process(main_part, &sel));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)LV_PART_MAIN, (uint32_t)sel);

    char both[] = "style_radius-default-main";
    TEST_ASSERT_EQUAL_STRING("style_radius", lv_xml_style_string_process(both, &sel));
    TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)sel);

    /* And the same two tokens through the selector= path. */
    TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)lv_xml_style_selector_text_to_enum("default"));
    TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)lv_xml_style_selector_text_to_enum("main"));
    TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)lv_xml_style_selector_text_to_enum("default|main"));
    log_capture_stop();

    TEST_ASSERT_FALSE_MESSAGE(log_contains("unknown token"),
                              "a legitimately zero-valued token was reported as unknown");

    /* A non-zero token next to a zero-valued one still resolves normally. */
    log_capture_start();
    char mixed[] = "style_radius-main-pressed";
    TEST_ASSERT_EQUAL_STRING("style_radius", lv_xml_style_string_process(mixed, &sel));
    log_capture_stop();
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(LV_PART_MAIN | LV_STATE_PRESSED), (uint32_t)sel);
    TEST_ASSERT_FALSE(log_contains("unknown token"));
}

/*===========================================================================
 * Selectors on real widgets: parts, states, the selector= attribute
 *==========================================================================*/

/**
 * `parts="main,indicator,knob"` on a single element must apply the style to
 * every named part and to no other. `<style>` supports `parts` too (see below);
 * this one exercises the `bind_style` form.
 */
static const char * STYLE_PARTS_XML =
    "<component>"
    "  <subjects>"
    "    <subject name=\"parts_on\" type=\"int\" value=\"1\"/>"
    "  </subjects>"
    "  <styles>"
    "    <style name=\"tri\" pad_top=\"23\"/>"
    "  </styles>"
    "  <view extends=\"lv_obj\" name=\"parts_root\">"
    "    <lv_slider name=\"sl\">"
    "      <bind_style name=\"tri\" subject=\"parts_on\" ref_value=\"1\""
    "                  parts=\"main,indicator,knob\"/>"
    "    </lv_slider>"
    "  </view>"
    "</component>";

static void test_parts_attribute_applies_one_style_to_every_named_part(void)
{
    ASSERT_XML_REGISTERS("style_parts", STYLE_PARTS_XML);

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_parts", NULL);
    helix_test_pump(30);

    lv_obj_t * sl = ASSERT_NAMED(root, "sl");

    /* Each part is asserted independently: a bug that applied the style once
     * (to whichever part happened to be last) would pass a single assertion. */
    ASSERT_STYLE_INT(sl, LV_STYLE_PAD_TOP, LV_PART_MAIN, 23);
    ASSERT_STYLE_INT(sl, LV_STYLE_PAD_TOP, LV_PART_INDICATOR, 23);
    ASSERT_STYLE_INT(sl, LV_STYLE_PAD_TOP, LV_PART_KNOB, 23);

    /* pad_top is not inheritable, so an unnamed part must not pick it up from
     * LV_PART_MAIN - this is what proves the list was honoured rather than the
     * style being blanket-applied. */
    ASSERT_STYLE_INT_NOT(sl, LV_STYLE_PAD_TOP, LV_PART_SCROLLBAR, 23);
}

/**
 * The plain <style> element honours `parts="..."` too.
 *
 * lv_obj_xml_style_apply() used to read only `selector`, so
 * `<style name="x" parts="indicator,knob"/>` applied x to LV_PART_MAIN and to
 * nothing else - silently, and while three of its four siblings
 * (<bind_style>, <bind_style_if_*>, <bind_style_if>) did support it, which is
 * exactly what made it look supported.
 */
static void test_plain_style_element_honours_the_parts_attribute(void)
{
    ASSERT_XML_REGISTERS("style_parts_plain",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"tri\" pad_top=\"23\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"pi_root\">"
                         "    <lv_slider name=\"sl\">"
                         "      <style name=\"tri\" parts=\"indicator,knob\"/>"
                         "    </lv_slider>"
                         "  </view>"
                         "</component>");

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_parts_plain", NULL);
    helix_test_pump(30);

    lv_obj_t * sl = ASSERT_NAMED(root, "sl");

    /* Each named part gets it, asserted independently. */
    ASSERT_STYLE_INT(sl, LV_STYLE_PAD_TOP, LV_PART_INDICATOR, 23);
    ASSERT_STYLE_INT(sl, LV_STYLE_PAD_TOP, LV_PART_KNOB, 23);
    /* LV_PART_MAIN was NOT named, so it must not receive it - that is what
     * proves the list replaced the default selector rather than adding to it.
     * pad_top is not inheritable, so nothing can leak in from elsewhere. */
    ASSERT_STYLE_INT_NOT(sl, LV_STYLE_PAD_TOP, LV_PART_MAIN, 23);
}

/**
 * `parts=` composes with `selector=` on the plain element the same way it does
 * on <bind_style>: the state bits from `selector` ride along on every part.
 */
static void test_plain_style_parts_carry_the_state_bits_from_the_selector_attribute(void)
{
    ASSERT_XML_REGISTERS("style_parts_state",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"tri\" pad_top=\"29\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"ps_root\">"
                         "    <lv_slider name=\"sl\">"
                         "      <style name=\"tri\" selector=\"pressed\" parts=\"indicator,knob\"/>"
                         "    </lv_slider>"
                         "  </view>"
                         "</component>");

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_parts_state", NULL);
    helix_test_pump(30);

    lv_obj_t * sl = ASSERT_NAMED(root, "sl");

    /* Not pressed: the style must not be in effect anywhere. */
    ASSERT_STYLE_INT_NOT(sl, LV_STYLE_PAD_TOP, LV_PART_INDICATOR, 29);
    ASSERT_STYLE_INT_NOT(sl, LV_STYLE_PAD_TOP, LV_PART_KNOB, 29);

    lv_obj_add_state(sl, LV_STATE_PRESSED);
    helix_test_pump(30);

    ASSERT_STYLE_INT(sl, LV_STYLE_PAD_TOP, LV_PART_INDICATOR, 29);
    ASSERT_STYLE_INT(sl, LV_STYLE_PAD_TOP, LV_PART_KNOB, 29);
    ASSERT_STYLE_INT_NOT(sl, LV_STYLE_PAD_TOP, LV_PART_MAIN, 29);
}

/**
 * No `parts=` at all must still behave exactly as before - `selector=` alone,
 * and the LV_PART_MAIN default when neither is given.
 */
static void test_plain_style_without_parts_still_uses_the_selector_alone(void)
{
    ASSERT_XML_REGISTERS("style_no_parts",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"tri\" pad_top=\"31\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"np_root\">"
                         "    <lv_slider name=\"sl_plain\">"
                         "      <style name=\"tri\"/>"
                         "    </lv_slider>"
                         "    <lv_slider name=\"sl_sel\">"
                         "      <style name=\"tri\" selector=\"knob\"/>"
                         "    </lv_slider>"
                         "  </view>"
                         "</component>");

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_no_parts", NULL);
    helix_test_pump(30);

    lv_obj_t * plain = ASSERT_NAMED(root, "sl_plain");
    ASSERT_STYLE_INT(plain, LV_STYLE_PAD_TOP, LV_PART_MAIN, 31);
    ASSERT_STYLE_INT_NOT(plain, LV_STYLE_PAD_TOP, LV_PART_KNOB, 31);

    lv_obj_t * sel = ASSERT_NAMED(root, "sl_sel");
    ASSERT_STYLE_INT(sel, LV_STYLE_PAD_TOP, LV_PART_KNOB, 31);
    ASSERT_STYLE_INT_NOT(sel, LV_STYLE_PAD_TOP, LV_PART_MAIN, 31);
}

/** The `selector=` attribute form, targeting a part. */
static void test_selector_attribute_scopes_a_style_to_a_single_part(void)
{
    ASSERT_XML_REGISTERS("style_selector_part",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"knobby\" pad_top=\"17\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"sp_root\">"
                         "    <lv_slider name=\"sl\">"
                         "      <style name=\"knobby\" selector=\"knob\"/>"
                         "    </lv_slider>"
                         "    <lv_slider name=\"sl_plain\"/>"
                         "  </view>"
                         "</component>");

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_selector_part", NULL);
    helix_test_pump(30);

    lv_obj_t * sl = ASSERT_NAMED(root, "sl");
    ASSERT_STYLE_INT(sl, LV_STYLE_PAD_TOP, LV_PART_KNOB, 17);
    ASSERT_STYLE_INT_NOT(sl, LV_STYLE_PAD_TOP, LV_PART_MAIN, 17);
    ASSERT_STYLE_INT_NOT(sl, LV_STYLE_PAD_TOP, LV_PART_INDICATOR, 17);

    ASSERT_STYLE_INT_NOT(ASSERT_NAMED(root, "sl_plain"), LV_STYLE_PAD_TOP, LV_PART_KNOB, 17);
}

/**
 * A state-qualified selector must be inert until the object enters that state.
 * Two objects share one style: one declares the state in XML, one does not.
 */
static const char * STYLE_STATE_XML =
    "<component>"
    "  <styles>"
    "    <style name=\"hot\" radius=\"41\"/>"
    "    <style name=\"greyed\" border_width=\"13\"/>"
    "  </styles>"
    "  <view extends=\"lv_obj\" name=\"state_root\">"
    "    <lv_obj name=\"unchecked\">"
    "      <style name=\"hot\" selector=\"checked\"/>"
    "    </lv_obj>"
    "    <lv_obj name=\"checked_one\" checked=\"true\">"
    "      <style name=\"hot\" selector=\"checked\"/>"
    "    </lv_obj>"
    "    <lv_obj name=\"enabled_one\">"
    "      <style name=\"greyed\" selector=\"disabled\"/>"
    "    </lv_obj>"
    "    <lv_obj name=\"disabled_one\" disabled=\"true\">"
    "      <style name=\"greyed\" selector=\"disabled\"/>"
    "    </lv_obj>"
    "  </view>"
    "</component>";

static void test_state_qualified_style_applies_only_in_that_state(void)
{
    ASSERT_XML_REGISTERS("style_state", STYLE_STATE_XML);

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_state", NULL);
    helix_test_pump(30);

    lv_obj_t * unchecked   = ASSERT_NAMED(root, "unchecked");
    lv_obj_t * checked_one = ASSERT_NAMED(root, "checked_one");

    ASSERT_STATE(checked_one, LV_STATE_CHECKED);
    TEST_ASSERT_FALSE_MESSAGE(lv_obj_has_state(unchecked, LV_STATE_CHECKED),
                              "the control object must not be checked, or the test proves nothing");

    ASSERT_STYLE_INT(checked_one, LV_STYLE_RADIUS, LV_PART_MAIN, 41);
    ASSERT_STYLE_INT_NOT(unchecked, LV_STYLE_RADIUS, LV_PART_MAIN, 41);

    /* Entering the state at runtime must switch the same object over - the
     * style really is state-conditional, not just "applied at build time to
     * whichever object happened to be checked". */
    lv_obj_add_state(unchecked, LV_STATE_CHECKED);
    helix_test_pump(30);
    ASSERT_STYLE_INT(unchecked, LV_STYLE_RADIUS, LV_PART_MAIN, 41);

    lv_obj_remove_state(unchecked, LV_STATE_CHECKED);
    helix_test_pump(30);
    ASSERT_STYLE_INT_NOT(unchecked, LV_STYLE_RADIUS, LV_PART_MAIN, 41);

    /* Same again for `disabled`, which is a different bit and a different
     * XML attribute path. */
    ASSERT_STYLE_INT(ASSERT_NAMED(root, "disabled_one"), LV_STYLE_BORDER_WIDTH, LV_PART_MAIN, 13);
    ASSERT_STYLE_INT_NOT(ASSERT_NAMED(root, "enabled_one"), LV_STYLE_BORDER_WIDTH, LV_PART_MAIN, 13);
}

/** The inline `style_<prop>-<state>` attribute form, end to end. */
static void test_inline_style_attribute_with_a_state_suffix_applies_only_in_that_state(void)
{
    ASSERT_XML_REGISTERS("style_inline_state",
                         "<component>"
                         "  <view extends=\"lv_obj\" name=\"is_root\">"
                         "    <lv_obj name=\"tgt\" style_radius=\"7\" style_radius-checked=\"43\"/>"
                         "  </view>"
                         "</component>");

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_inline_state", NULL);
    helix_test_pump(30);

    lv_obj_t * tgt = ASSERT_NAMED(root, "tgt");
    ASSERT_STYLE_INT(tgt, LV_STYLE_RADIUS, LV_PART_MAIN, 7);

    lv_obj_add_state(tgt, LV_STATE_CHECKED);
    helix_test_pump(30);
    ASSERT_STYLE_INT(tgt, LV_STYLE_RADIUS, LV_PART_MAIN, 43);

    lv_obj_remove_state(tgt, LV_STATE_CHECKED);
    helix_test_pump(30);
    ASSERT_STYLE_INT(tgt, LV_STYLE_RADIUS, LV_PART_MAIN, 7);
}

/*===========================================================================
 * Token styles: an inline color written as `#const` remembers the const
 *==========================================================================*/

static uint32_t local_color(lv_obj_t * obj, lv_style_prop_t prop, lv_style_selector_t selector)
{
    lv_style_value_t v;
    TEST_ASSERT_EQUAL_INT_MESSAGE(LV_STYLE_RES_FOUND, lv_obj_get_local_style_prop(obj, prop, &v, selector),
                                  "no local style value to read");
    return lv_color_to_int(v.color);
}

static const char * TOKEN_STYLE_XML =
    "<component>"
    "  <view extends=\"lv_obj\" name=\"tok_root\">"
    "    <lv_obj name=\"tok\" style_bg_color=\"#tok_accent\" style_border_color=\"#tok_accent\"/>"
    "    <lv_obj name=\"hex\" style_bg_color=\"#123456\" style_border_color=\"0x654321\"/>"
    "    <lv_obj name=\"sel\" style_bg_color-checked=\"#tok_accent\"/>"
    "    <lv_label name=\"lbl\" text=\"x\" style_text_color=\"#tok_accent\"/>"
    "  </view>"
    "</component>";

static lv_obj_t * create_token_root(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    ASSERT_XML_REGISTERS("token_style", TOKEN_STYLE_XML);
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "token_style", NULL);
    helix_test_pump(30);
    return root;
}

static void test_inline_token_and_literal_colors_are_both_authored(void)
{
    lv_obj_t * root = create_token_root();
    lv_obj_t * tok = ASSERT_NAMED(root, "tok");
    lv_obj_t * hex = ASSERT_NAMED(root, "hex");

    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(tok, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(tok, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(tok, LV_STYLE_BORDER_COLOR, LV_PART_MAIN));
    TEST_ASSERT_FALSE(lv_xml_obj_has_authored_style(tok, LV_STYLE_TEXT_COLOR, LV_PART_MAIN));

    TEST_ASSERT_EQUAL_HEX32(0x123456, local_color(hex, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(hex, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(hex, LV_STYLE_BORDER_COLOR, LV_PART_MAIN));
    TEST_ASSERT_FALSE(lv_xml_obj_has_authored_style(hex, LV_STYLE_TEXT_COLOR, LV_PART_MAIN));
    TEST_ASSERT_FALSE(lv_xml_obj_has_authored_style(root, LV_STYLE_BG_COLOR, LV_PART_MAIN));
}

static void test_inline_token_color_with_a_state_suffix_is_recorded_with_its_selector(void)
{
    lv_obj_t * sel = ASSERT_NAMED(create_token_root(), "sel");

    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(sel, LV_STYLE_BG_COLOR, LV_STATE_CHECKED));
    TEST_ASSERT_FALSE(lv_xml_obj_has_authored_style(sel, LV_STYLE_BG_COLOR, LV_PART_MAIN));
}

static void test_reapply_after_a_const_change_updates_every_recorded_color(void)
{
    lv_obj_t * root = create_token_root();

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_xml_reapply_token_styles(root);

    lv_obj_t * tok = ASSERT_NAMED(root, "tok");
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, local_color(tok, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, local_color(tok, LV_STYLE_BORDER_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, local_color(ASSERT_NAMED(root, "sel"), LV_STYLE_BG_COLOR, LV_STATE_CHECKED));
    TEST_ASSERT_EQUAL_HEX32(0x123456, local_color(ASSERT_NAMED(root, "hex"), LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x654321, local_color(ASSERT_NAMED(root, "hex"), LV_STYLE_BORDER_COLOR, LV_PART_MAIN));

    /*A second change still lands: the record tracks what it last wrote.*/
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x2233CC"));
    lv_xml_reapply_token_styles(root);
    TEST_ASSERT_EQUAL_HEX32(0x2233CC, local_color(tok, LV_STYLE_BG_COLOR, LV_PART_MAIN));
}

static void test_reapply_leaves_a_color_changed_after_creation_alone(void)
{
    lv_obj_t * root = create_token_root();
    lv_obj_t * tok = ASSERT_NAMED(root, "tok");

    lv_obj_set_style_bg_color(tok, lv_color_hex(0xEE0000), LV_PART_MAIN);
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_xml_reapply_token_styles(root);

    TEST_ASSERT_EQUAL_HEX32(0xEE0000, local_color(tok, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, local_color(tok, LV_STYLE_BORDER_COLOR, LV_PART_MAIN));
}

static void test_token_color_record_is_freed_with_its_object(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    ASSERT_XML_REGISTERS("token_style", TOKEN_STYLE_XML);

    size_t after_cycle[4];
    for(int i = 0; i < 4; i++) {
        lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "token_style", NULL);
        lv_obj_delete(root);
        helix_test_pump(30);
        lv_mem_monitor_t mon;
        lv_mem_monitor(&mon);
        after_cycle[i] = mon.free_size;
    }
    /*Cycle 0 warms the allocator's size classes up; 1..3 are steady state.*/
    for(int i = 2; i < 4; i++) {
        TEST_ASSERT_EQUAL_size_t_MESSAGE(after_cycle[1], after_cycle[i],
                                         "a deleted object left its token-style record behind");
    }

    /*A new object, likely at a recycled address, inherits nothing.*/
    lv_obj_t * fresh = lv_obj_create(helix_test_env_screen());
    lv_obj_set_style_bg_color(fresh, lv_color_hex(0xFF8800), LV_PART_MAIN);
    TEST_ASSERT_FALSE(lv_xml_obj_has_authored_style(fresh, LV_STYLE_BG_COLOR, LV_PART_MAIN));
}

static void test_token_color_on_a_label_is_recorded_through_the_obj_apply_chain(void)
{
    lv_obj_t * root = create_token_root();
    lv_obj_t * lbl = ASSERT_NAMED(root, "lbl");

    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(lbl, LV_STYLE_TEXT_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_xml_reapply_token_styles(root);
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, local_color(lbl, LV_STYLE_TEXT_COLOR, LV_PART_MAIN));
}

/** An instance attribute lands on the view's root after the view's own attrs,
 *  so it is the later write of the same prop+selector and decides the record:
 *  token over token, literal over token, token over literal. */
static void test_a_later_inline_write_replaces_the_record(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_other", "0x0000FF"));
    ASSERT_XML_REGISTERS("tok_leaf",
                         "<component><view extends=\"lv_obj\" style_bg_color=\"#tok_accent\"/></component>");
    ASSERT_XML_REGISTERS("lit_leaf",
                         "<component><view extends=\"lv_obj\" style_bg_color=\"0x222222\"/></component>");
    ASSERT_XML_REGISTERS("tok_override",
                         "<component>"
                         "  <view extends=\"lv_obj\">"
                         "    <tok_leaf name=\"to_hex\" style_bg_color=\"0x111111\"/>"
                         "    <tok_leaf name=\"to_other\" style_bg_color=\"#tok_other\"/>"
                         "    <lit_leaf name=\"lit_to_tok\" style_bg_color=\"#tok_other\"/>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "tok_override", NULL);
    helix_test_pump(30);

    lv_obj_t * to_hex = ASSERT_NAMED(root, "to_hex");
    lv_obj_t * to_other = ASSERT_NAMED(root, "to_other");
    lv_obj_t * lit_to_tok = ASSERT_NAMED(root, "lit_to_tok");
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(to_hex, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(to_other, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(lit_to_tok, LV_STYLE_BG_COLOR, LV_PART_MAIN));

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_other", "0x2233CC"));
    lv_xml_reapply_token_styles(root);
    TEST_ASSERT_EQUAL_HEX32(0x111111, local_color(to_hex, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x2233CC, local_color(to_other, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x2233CC, local_color(lit_to_tok, LV_STYLE_BG_COLOR, LV_PART_MAIN));
}

/** A literal stays authored and re-apply never rewrites it, even when its
 *  value happens to equal a const's. */
static void test_literal_colors_are_authored_and_reapply_leaves_them(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    ASSERT_XML_REGISTERS("lit_colors",
                         "<component>"
                         "  <view extends=\"lv_obj\">"
                         "    <lv_label name=\"qr_text\" text=\"x\" style_text_color=\"#FFFFFF\""
                         "     style_bg_color=\"0x000000\" style_border_color=\"0xFF8800\"/>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "lit_colors", NULL);
    helix_test_pump(30);
    lv_obj_t * qr = ASSERT_NAMED(root, "qr_text");

    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(qr, LV_STYLE_TEXT_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(qr, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(qr, LV_STYLE_BORDER_COLOR, LV_PART_MAIN));

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_xml_reapply_token_styles(root);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF, local_color(qr, LV_STYLE_TEXT_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x000000, local_color(qr, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(qr, LV_STYLE_BORDER_COLOR, LV_PART_MAIN));
}

/** A color reaching a view through a component `$prop` is authored as the
 *  instance tag wrote it: a global `#const` stays a token and follows a const
 *  change, through every `$prop` hop, and a literal keeps its color. */
static void test_a_color_passed_through_a_component_prop_keeps_its_token(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    ASSERT_XML_REGISTERS("tint_box",
                         "<component>"
                         "  <api><prop name=\"tint\" type=\"color\" default=\"0x00FF00\"/></api>"
                         "  <view extends=\"lv_obj\">"
                         "    <lv_obj name=\"box\" style_bg_color=\"$tint\"/>"
                         "  </view>"
                         "</component>");
    /* A wrapper that forwards its own prop, the way overlay_panel forwards bg_color. */
    ASSERT_XML_REGISTERS("tint_wrap",
                         "<component>"
                         "  <api><prop name=\"wrap_tint\" type=\"color\" default=\"0x00FF00\"/></api>"
                         "  <view extends=\"lv_obj\">"
                         "    <tint_box name=\"inner\" tint=\"$wrap_tint\"/>"
                         "  </view>"
                         "</component>");
    ASSERT_XML_REGISTERS("tint_user",
                         "<component>"
                         "  <view extends=\"lv_obj\">"
                         "    <tint_box name=\"via_token\" tint=\"#tok_accent\"/>"
                         "    <tint_box name=\"via_literal\" tint=\"0x123456\"/>"
                         "    <tint_box name=\"via_hex\" tint=\"#123456\"/>"
                         "    <tint_wrap name=\"via_two_hops\" wrap_tint=\"#tok_accent\"/>"
                         "    <tint_box name=\"via_same_text\" tint=\"0xFF8800\"/>"
                         "  </view>"
                         "</component>");
    /* A component-local const of the same name and value is not the global one. */
    ASSERT_XML_REGISTERS("tint_local_user",
                         "<component>"
                         "  <consts><color name=\"tok_accent\" value=\"0xFF8800\"/></consts>"
                         "  <view extends=\"lv_obj\">"
                         "    <tint_box name=\"via_local\" tint=\"#tok_accent\"/>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "tint_user", NULL);
    lv_obj_t * local_root = XML_CREATE(helix_test_env_screen(), "tint_local_user", NULL);
    helix_test_pump(30);

    lv_obj_t * tok_box = ASSERT_NAMED(ASSERT_NAMED(root, "via_token"), "box");
    lv_obj_t * lit_box = ASSERT_NAMED(ASSERT_NAMED(root, "via_literal"), "box");
    lv_obj_t * hex_box = ASSERT_NAMED(ASSERT_NAMED(root, "via_hex"), "box");
    lv_obj_t * hop_box = ASSERT_NAMED(ASSERT_NAMED(ASSERT_NAMED(root, "via_two_hops"), "inner"), "box");
    lv_obj_t * same_box = ASSERT_NAMED(ASSERT_NAMED(root, "via_same_text"), "box");
    lv_obj_t * local_box = ASSERT_NAMED(ASSERT_NAMED(local_root, "via_local"), "box");
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(same_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(local_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(tok_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x123456, local_color(lit_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x123456, local_color(hex_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(hop_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(tok_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(lit_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(hex_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(hop_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_xml_reapply_token_styles(root);
    lv_xml_reapply_token_styles(local_root);
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, local_color(tok_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, local_color(hop_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x123456, local_color(lit_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x123456, local_color(hex_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(same_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(local_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
}

/** A subject-bound `<if>` body is rebuilt from a snapshot of the instance's
 *  attributes. A `#const` passed down through a `$prop` into that body is
 *  resolved again at each rebuild, as the const is then, and stays a token;
 *  `${tint}` composed into text sees the const's value, not its name. */
static void test_a_prop_token_color_in_a_rebuilt_if_body_resolves_fresh_and_stays_a_token(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    ASSERT_XML_REGISTERS("frag_tint",
                         "<component>"
                         "  <api><prop name=\"tint\" type=\"color\" default=\"0x00FF00\"/></api>"
                         "  <subjects><subject name=\"on\" type=\"int\" value=\"1\"/></subjects>"
                         "  <view extends=\"lv_obj\">"
                         "    <if cond=\"on gt 0\">"
                         "<lv_obj name=\"box\" style_bg_color=\"$tint\"/>"
                         "<lv_label name=\"lbl\" text=\"tint ${tint}\"/>"
                         "<else/><lv_obj name=\"off\"/>"
                         "</if>"
                         "  </view>"
                         "</component>");
    ASSERT_XML_REGISTERS("frag_tint_user",
                         "<component>"
                         "  <view extends=\"lv_obj\">"
                         "    <frag_tint name=\"via_token\" tint=\"#tok_accent\"/>"
                         "    <frag_tint name=\"via_literal\" tint=\"0x123456\"/>"
                         "    <frag_tint name=\"via_same_text\" tint=\"0xFF8800\"/>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "frag_tint_user", NULL);
    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("frag_tint");
    TEST_ASSERT_NOT_NULL(scope);
    lv_subject_t * on = lv_xml_get_subject(scope, "on");
    TEST_ASSERT_NOT_NULL_MESSAGE(on, "the scope subject driving the <if> is missing");
    helix_test_pump(30);
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(ASSERT_NAMED(ASSERT_NAMED(root, "via_token"), "box"),
                                                  LV_STYLE_BG_COLOR, LV_PART_MAIN));

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_subject_set_int(on, 0);
    helix_test_pump(50);
    lv_subject_set_int(on, 1);
    helix_test_pump(50);

    lv_obj_t * tok_box = ASSERT_NAMED(ASSERT_NAMED(root, "via_token"), "box");
    lv_obj_t * lit_box = ASSERT_NAMED(ASSERT_NAMED(root, "via_literal"), "box");
    lv_obj_t * same_box = ASSERT_NAMED(ASSERT_NAMED(root, "via_same_text"), "box");
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, local_color(tok_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x123456, local_color(lit_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    /* The same text as the const's first value is still the author's literal. */
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, local_color(same_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(tok_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_STRING("tint 0x00AA11",
                             lv_label_get_text(ASSERT_NAMED(ASSERT_NAMED(root, "via_token"), "lbl")));

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x2233CC"));
    lv_xml_reapply_token_styles(root);
    TEST_ASSERT_EQUAL_HEX32(0x2233CC, local_color(tok_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX32(0x123456, local_color(lit_box, LV_STYLE_BG_COLOR, LV_PART_MAIN));
}

/** Instance attributes reach the view root through a filtered copy of the
 *  attribute array, so the token is matched by value, not by array slot. */
static void test_token_color_on_a_component_instance_tag_is_recorded_and_reapplied(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    ASSERT_XML_REGISTERS("tok_child", "<component><view extends=\"lv_obj\"/></component>");
    ASSERT_XML_REGISTERS("tok_parent",
                         "<component>"
                         "  <view extends=\"lv_obj\">"
                         "    <tok_child name=\"inst\" width=\"40\" style_bg_color=\"#tok_accent\"/>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "tok_parent", NULL);
    helix_test_pump(30);

    lv_obj_t * inst = ASSERT_NAMED(root, "inst");
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(inst, LV_STYLE_BG_COLOR, LV_PART_MAIN));

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_xml_reapply_token_styles(root);
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, local_color(inst, LV_STYLE_BG_COLOR, LV_PART_MAIN));
}

/** One const resolves to one value pointer, so every prop naming it on an
 *  element shares one side-table slot, and a distinct token after more shared
 *  props than there are slots still finds a slot of its own. */
static void test_many_props_sharing_one_token_on_one_element_all_record_and_reapply(void)
{
    static const lv_style_prop_t props[] = {
        LV_STYLE_TEXT_COLOR, LV_STYLE_BG_COLOR, LV_STYLE_BG_GRAD_COLOR, LV_STYLE_BORDER_COLOR,
        LV_STYLE_OUTLINE_COLOR, LV_STYLE_SHADOW_COLOR, LV_STYLE_IMAGE_RECOLOR, LV_STYLE_LINE_COLOR,
        LV_STYLE_ARC_COLOR, LV_STYLE_RECOLOR,
    };
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_other", "0x0000FF"));
    ASSERT_XML_REGISTERS("tok_shared",
                         "<component>"
                         "  <view extends=\"lv_obj\">"
                         "    <lv_obj name=\"many\" style_text_color=\"#tok_accent\" style_bg_color=\"#tok_accent\""
                         "     style_bg_grad_color=\"#tok_accent\" style_border_color=\"#tok_accent\""
                         "     style_outline_color=\"#tok_accent\" style_shadow_color=\"#tok_accent\""
                         "     style_image_recolor=\"#tok_accent\" style_line_color=\"#tok_accent\""
                         "     style_arc_color=\"#tok_accent\" style_recolor=\"#tok_other\"/>"
                         "  </view>"
                         "</component>");
    /*Every prop but the last shares tok_accent; the last names tok_other.*/
    const size_t n = sizeof(props) / sizeof(props[0]);
    TEST_ASSERT_GREATER_THAN_INT(LV_XML_TOKEN_SLOTS, (int)(n - 1));
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "tok_shared", NULL);
    helix_test_pump(30);
    lv_obj_t * many = ASSERT_NAMED(root, "many");

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_other", "0x00AA11"));
    lv_xml_reapply_token_styles(root);
    for(size_t i = 0; i < n; i++) {
        TEST_ASSERT_TRUE_MESSAGE(lv_xml_obj_has_authored_style(many, props[i], LV_PART_MAIN),
                                 helix_xml_assert_msgf("prop #%u not recorded", (unsigned)i));
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x00AA11, local_color(many, props[i], LV_PART_MAIN),
                                        helix_xml_assert_msgf("prop #%u not re-applied", (unsigned)i));
    }
}

/** Re-apply resolves by name in the global scope, so a component-local const
 *  that shadows a global would come back as the global's value. It is kept as
 *  an authored literal instead. */
static void test_a_component_local_const_shadowing_a_global_is_kept_as_a_literal(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    ASSERT_XML_REGISTERS("tok_local",
                         "<component>"
                         "  <consts><const name=\"tok_accent\" value=\"0x00FF00\"/></consts>"
                         "  <view extends=\"lv_obj\">"
                         "    <lv_obj name=\"shadowed\" style_bg_color=\"#tok_accent\"/>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "tok_local", NULL);
    helix_test_pump(30);

    lv_obj_t * shadowed = ASSERT_NAMED(root, "shadowed");
    TEST_ASSERT_EQUAL_HEX32(0x00FF00, local_color(shadowed, LV_STYLE_BG_COLOR, LV_PART_MAIN));
    TEST_ASSERT_TRUE(lv_xml_obj_has_authored_style(shadowed, LV_STYLE_BG_COLOR, LV_PART_MAIN));

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_xml_reapply_token_styles(root);
    TEST_ASSERT_EQUAL_HEX32(0x00FF00, local_color(shadowed, LV_STYLE_BG_COLOR, LV_PART_MAIN));
}

/** A named `<style>` resolves its `#const` values once, at registration; the
 *  style-token pass rewrites them in the lv_style_t, so every widget using the
 *  style follows a const change. A literal in the same style stays put. */
static void count_style_changed_cb(lv_event_t * e)
{
    (*(int *)lv_event_get_user_data(e))++;
}

static void test_a_component_style_token_color_follows_a_const_change(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    ASSERT_XML_REGISTERS("tok_styled",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"pill\" bg_color=\"#tok_accent\" border_color=\"0x123456\""
                         "           text_color=\"#tok_accent\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\">"
                         "    <lv_obj name=\"a\"><style name=\"pill\"/></lv_obj>"
                         "    <lv_obj name=\"b\"><style name=\"pill\" selector=\"checked\"/></lv_obj>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "tok_styled", NULL);
    helix_test_pump(30);
    lv_obj_t * a = ASSERT_NAMED(root, "a");
    lv_obj_t * b = ASSERT_NAMED(root, "b");
    TEST_ASSERT_EQUAL_HEX32(0xFF8800, lv_color_to_int(lv_obj_get_style_bg_color(a, LV_PART_MAIN)));
    int style_changed = 0;
    lv_obj_add_event_cb(a, count_style_changed_cb, LV_EVENT_STYLE_CHANGED, &style_changed);

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_xml_reapply_style_tokens();
    helix_test_pump(30);
    /*Widgets using the style are told, so they redraw; an unchanged style is not reported.*/
    TEST_ASSERT_GREATER_THAN_INT(0, style_changed);
    style_changed = 0;
    lv_xml_reapply_style_tokens();
    TEST_ASSERT_EQUAL_INT(0, style_changed);

    TEST_ASSERT_EQUAL_HEX32(0x00AA11, lv_color_to_int(lv_obj_get_style_bg_color(a, LV_PART_MAIN)));
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, lv_color_to_int(lv_obj_get_style_text_color(a, LV_PART_MAIN)));
    TEST_ASSERT_EQUAL_HEX32(0x123456, lv_color_to_int(lv_obj_get_style_border_color(a, LV_PART_MAIN)));
    lv_obj_add_state(b, LV_STATE_CHECKED);
    helix_test_pump(30);
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, lv_color_to_int(lv_obj_get_style_bg_color(b, LV_PART_MAIN)));
}

/** A length set from a global `#const` in a component style follows a const
 *  change the same way a color does, so a built widget resizes in place. A
 *  literal length in the same style stays put. */
static void test_a_component_style_token_length_follows_a_const_change(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_bar", "76"));
    ASSERT_XML_REGISTERS("tok_sized",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"bar\" width=\"#tok_bar\" height=\"40\" pad_top=\"#tok_bar\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" width=\"400\" height=\"400\">"
                         "    <lv_obj name=\"a\"><style name=\"bar\"/></lv_obj>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "tok_sized", NULL);
    helix_test_pump(30);
    lv_obj_t * a = ASSERT_NAMED(root, "a");
    lv_obj_update_layout(root);
    TEST_ASSERT_EQUAL_INT(76, lv_obj_get_width(a));
    const int32_t literal_h = lv_obj_get_height(a);

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_bar", "54"));
    lv_xml_reapply_style_tokens();
    lv_obj_update_layout(root);

    TEST_ASSERT_EQUAL_INT(54, lv_obj_get_width(a));
    TEST_ASSERT_EQUAL_INT(54, lv_obj_get_style_pad_top(a, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_INT(literal_h, lv_obj_get_height(a));
}

/** A re-read const reads as its registration read it: a percentage on a padding
 *  is the integer lv_xml_atoi takes, on a width it is LV_PCT. */
static void test_a_reapplied_length_const_reads_with_its_registration_parser(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_pct", "5%"));
    ASSERT_XML_REGISTERS("tok_pct_user",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"s\" pad_top=\"#tok_pct\" width=\"#tok_pct\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" width=\"400\" height=\"400\">"
                         "    <lv_obj name=\"a\"><style name=\"s\"/></lv_obj>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "tok_pct_user", NULL);
    helix_test_pump(30);
    lv_obj_t * a = ASSERT_NAMED(root, "a");
    TEST_ASSERT_EQUAL_INT(5, lv_obj_get_style_pad_top(a, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_INT(LV_PCT(5), lv_obj_get_style_width(a, LV_PART_MAIN));

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_pct", "8%"));
    lv_xml_reapply_style_tokens();

    TEST_ASSERT_EQUAL_INT(8, lv_obj_get_style_pad_top(a, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_INT(LV_PCT(8), lv_obj_get_style_width(a, LV_PART_MAIN));
}

/** Every report walks the whole display, so a pass reports once however many
 *  styles it changed: a widget using two changed styles hears exactly what it
 *  hears when one of them changes. */
static void test_style_token_reapply_reports_once_however_many_styles_changed(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_a", "0xFF8800"));
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_b", "0xFF8800"));
    ASSERT_XML_REGISTERS("tok_two_styles",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"s1\" bg_color=\"#tok_a\"/>"
                         "    <style name=\"s2\" border_color=\"#tok_b\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\">"
                         "    <lv_obj name=\"both\"><style name=\"s1\"/><style name=\"s2\"/></lv_obj>"
                         "  </view>"
                         "</component>");
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "tok_two_styles", NULL);
    helix_test_pump(30);
    lv_obj_t * both = ASSERT_NAMED(root, "both");
    int style_changed = 0;
    lv_obj_add_event_cb(both, count_style_changed_cb, LV_EVENT_STYLE_CHANGED, &style_changed);

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_a", "0x00AA11"));
    lv_xml_reapply_style_tokens();
    const int one_style = style_changed;
    TEST_ASSERT_GREATER_THAN_INT(0, one_style);

    style_changed = 0;
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_a", "0x2233CC"));
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_b", "0x2233CC"));
    lv_xml_reapply_style_tokens();
    TEST_ASSERT_EQUAL_INT(one_style, style_changed);
    TEST_ASSERT_EQUAL_HEX32(0x2233CC, lv_color_to_int(lv_obj_get_style_border_color(both, LV_PART_MAIN)));
}

/** Re-registering a style (a hot reload) rewrites each property it names, so
 *  a token that became a literal stops following the const. */
static void test_re_registering_a_style_property_as_a_literal_drops_its_token(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_const(NULL, "tok_accent", "0xFF8800"));
    const char * attrs1[] = {"name", "rereg", "bg_color", "#tok_accent", "text_color", "#tok_accent", NULL};
    const char * attrs2[] = {"name", "rereg", "bg_color", "0x222222", NULL};
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_style(NULL, attrs1));
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_register_style(NULL, attrs2));
    lv_xml_style_t * xs = lv_xml_get_style_by_name(NULL, "rereg");
    TEST_ASSERT_NOT_NULL(xs);

    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK, (int)lv_xml_set_const(NULL, "tok_accent", "0x00AA11"));
    lv_xml_reapply_style_tokens();

    lv_style_value_t v;
    TEST_ASSERT_EQUAL_INT(LV_STYLE_RES_FOUND, lv_style_get_prop(&xs->style, LV_STYLE_BG_COLOR, &v));
    TEST_ASSERT_EQUAL_HEX32(0x222222, lv_color_to_int(v.color));
    TEST_ASSERT_EQUAL_INT(LV_STYLE_RES_FOUND, lv_style_get_prop(&xs->style, LV_STYLE_TEXT_COLOR, &v));
    TEST_ASSERT_EQUAL_HEX32(0x00AA11, lv_color_to_int(v.color));
}

/*===========================================================================
 * The cascade
 *==========================================================================*/

static const char * STYLE_CASCADE_XML =
    "<component>"
    "  <styles>"
    "    <style name=\"loud\" radius=\"41\" bg_color=\"0x00FF00\" pad_top=\"19\"/>"
    "  </styles>"
    "  <view extends=\"lv_obj\" name=\"cascade_root\">"
    "    <lv_obj name=\"inline_wins\" style_radius=\"9\" style_bg_color=\"0xFF0000\">"
    "      <style name=\"loud\"/>"
    "    </lv_obj>"
    "    <lv_obj name=\"style_only\">"
    "      <style name=\"loud\"/>"
    "    </lv_obj>"
    "  </view>"
    "</component>";

/**
 * The documented precedence rule: an inline `style_*` attribute becomes a LOCAL
 * style, and LVGL keeps local styles ahead of every added style in the lookup
 * order, so the attribute wins for the properties it names - and only those.
 */
static void test_inline_style_attribute_outranks_a_style_element(void)
{
    ASSERT_XML_REGISTERS("style_cascade", STYLE_CASCADE_XML);

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_cascade", NULL);
    helix_test_pump(30);

    lv_obj_t * inline_wins = ASSERT_NAMED(root, "inline_wins");
    lv_obj_t * style_only  = ASSERT_NAMED(root, "style_only");

    /* Control: with no inline attribute the <style> supplies everything. */
    ASSERT_STYLE_INT(style_only, LV_STYLE_RADIUS, LV_PART_MAIN, 41);
    ASSERT_STYLE_COLOR(style_only, LV_STYLE_BG_COLOR, LV_PART_MAIN, 0x00FF00);
    ASSERT_STYLE_INT(style_only, LV_STYLE_PAD_TOP, LV_PART_MAIN, 19);

    /* The contested properties go to the inline attribute, even though the
     * <style> child element is processed LATER in document order. */
    ASSERT_STYLE_INT(inline_wins, LV_STYLE_RADIUS, LV_PART_MAIN, 9);
    ASSERT_STYLE_COLOR(inline_wins, LV_STYLE_BG_COLOR, LV_PART_MAIN, 0xFF0000);

    /* An uncontested property still comes from the style: the inline attribute
     * overrides per-property, it does not shadow the whole style. */
    ASSERT_STYLE_INT(inline_wins, LV_STYLE_PAD_TOP, LV_PART_MAIN, 19);
}

static const char * STYLE_BIND_CASCADE_XML =
    "<component>"
    "  <subjects>"
    "    <subject name=\"bind_on\" type=\"int\" value=\"1\"/>"
    "  </subjects>"
    "  <styles>"
    "    <style name=\"loud\" radius=\"41\" pad_top=\"19\"/>"
    "  </styles>"
    "  <view extends=\"lv_obj\" name=\"bind_cascade_root\">"
    "    <lv_obj name=\"bound_inline\" style_radius=\"9\">"
    "      <bind_style name=\"loud\" subject=\"bind_on\" ref_value=\"1\"/>"
    "    </lv_obj>"
    "    <lv_obj name=\"bound_only\">"
    "      <bind_style name=\"loud\" subject=\"bind_on\" ref_value=\"1\"/>"
    "    </lv_obj>"
    "  </view>"
    "</component>";

/**
 * Same rule against `<bind_style>`, which is the form people actually reach for
 * and the one where the surprise is worst: the subject says the style is ON,
 * the style names the property, and the inline attribute still wins.
 */
static void test_inline_style_attribute_outranks_a_bound_style(void)
{
    ASSERT_XML_REGISTERS("style_bind_cascade", STYLE_BIND_CASCADE_XML);

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_bind_cascade", NULL);
    helix_test_pump(30);

    lv_obj_t * bound_inline = ASSERT_NAMED(root, "bound_inline");
    lv_obj_t * bound_only   = ASSERT_NAMED(root, "bound_only");

    /* Control: the bind is live (subject value == ref_value), so the style
     * is enabled and its radius shows through. */
    ASSERT_STYLE_INT(bound_only, LV_STYLE_RADIUS, LV_PART_MAIN, 41);

    ASSERT_STYLE_INT(bound_inline, LV_STYLE_RADIUS, LV_PART_MAIN, 9);
    ASSERT_STYLE_INT(bound_inline, LV_STYLE_PAD_TOP, LV_PART_MAIN, 19);
}

/*===========================================================================
 * Empty-subject bindings
 *==========================================================================*/

/*
 * A host application may register a subject under the EMPTY name - HelixScreen
 * registers an int-0 one so an optional subject prop left at its "" default
 * resolves silently instead of warning on every widget that declares it. That
 * makes "" a RESOLVABLE subject name: a style binding whose subject attribute
 * is empty resolves that subject, matches ref_value 0, and installs an ENABLED
 * style - which, added after the static <style>, is looked up first and
 * clobbers it. An empty subject means "no binding"; both <bind_style> forms
 * must skip it.
 */

/* File-static so the registered subject outlives the function that created it.
 * lv_deinit() at the end of each test deletes it; each test creates its own. */
static lv_subject_t * s_empty_name_subject;

static void empty_name_subject_register(void)
{
    s_empty_name_subject = helix_test_subject_int(0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        LV_RESULT_OK,
        (int)lv_xml_register_subject(NULL, "", s_empty_name_subject),
        "could not register the int-0 subject under the empty name");
}

static const char * STYLE_EMPTY_SUBJECT_XML =
    "<component>"
    "  <styles>"
    "    <style name=\"stat\" radius=\"9\"/>"
    "    <style name=\"loud\" radius=\"41\"/>"
    "  </styles>"
    "  <view extends=\"lv_obj\" name=\"empty_subject_root\">"
    "    <lv_obj name=\"via_bind\">"
    "      <style name=\"stat\"/>"
    "      <bind_style name=\"loud\" subject=\"\" ref_value=\"0\"/>"
    "    </lv_obj>"
    "    <lv_obj name=\"via_eq\">"
    "      <style name=\"stat\"/>"
    "      <bind_style_if_eq name=\"loud\" subject=\"\" ref_value=\"0\"/>"
    "    </lv_obj>"
    "  </view>"
    "</component>";

static void test_an_empty_subject_style_binding_installs_nothing(void)
{
    empty_name_subject_register();
    ASSERT_XML_REGISTERS("style_empty_subject", STYLE_EMPTY_SUBJECT_XML);

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_empty_subject", NULL);
    helix_test_pump(30);

    /* The static style's radius must survive on both objects. The empty-named
     * subject holds 0 and ref_value is 0, so a binding that resolved it would
     * be live at create time - and its style, added after the static one, is
     * found first by the lookup, with radius 41. */
    ASSERT_STYLE_INT(ASSERT_NAMED(root, "via_bind"), LV_STYLE_RADIUS, LV_PART_MAIN, 9);
    ASSERT_STYLE_INT(ASSERT_NAMED(root, "via_eq"), LV_STYLE_RADIUS, LV_PART_MAIN, 9);
}

/*===========================================================================
 * Gradients
 *==========================================================================*/

static const char * STYLE_GRAD_XML =
    "<component>"
    "  <gradients>"
    "    <horizontal name=\"warm\">"
    "      <stop color=\"0xFF0000\" offset=\"0\"/>"
    "      <stop color=\"0x0000FF\" offset=\"255\"/>"
    "    </horizontal>"
    "  </gradients>"
    "  <styles>"
    "    <style name=\"grad_style\" bg_grad=\"warm\"/>"
    "  </styles>"
    "  <view extends=\"lv_obj\" name=\"grad_root\">"
    "    <lv_obj name=\"via_style\">"
    "      <style name=\"grad_style\"/>"
    "    </lv_obj>"
    "    <lv_obj name=\"via_inline\" style_bg_grad=\"warm\"/>"
    "  </view>"
    "</component>";

static void test_gradient_declared_in_a_component_scope_is_resolvable_by_name(void)
{
    ASSERT_XML_REGISTERS("style_grad", STYLE_GRAD_XML);

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_grad");
    TEST_ASSERT_NOT_NULL(scope);

    lv_grad_dsc_t * g = lv_xml_component_get_grad(scope, "warm");
    TEST_ASSERT_NOT_NULL_MESSAGE(g, "a <gradient> declared in this scope must resolve by name");

    TEST_ASSERT_EQUAL_INT_MESSAGE(LV_GRAD_DIR_HOR, (int)g->dir,
                                  "<horizontal> must map to LV_GRAD_DIR_HOR");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(2, g->stops_count, "both <stop> elements must be recorded");
    TEST_ASSERT_EQUAL_HEX32(0xFF0000u, lv_color_to_u32(g->stops[0].color) & 0x00FFFFFFu);
    TEST_ASSERT_EQUAL_HEX32(0x0000FFu, lv_color_to_u32(g->stops[1].color) & 0x00FFFFFFu);
    TEST_ASSERT_EQUAL_UINT8(0, g->stops[0].frac);
    TEST_ASSERT_EQUAL_UINT8(255, g->stops[1].frac);

    /* A name that was never declared must not resolve to a neighbouring
     * gradient - the lookup is by name, not by position. */
    TEST_ASSERT_NULL(lv_xml_component_get_grad(scope, "cold"));
}

static void test_gradient_reference_reaches_the_widget_from_a_style_and_from_an_attribute(void)
{
    ASSERT_XML_REGISTERS("style_grad", STYLE_GRAD_XML);

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_grad");
    TEST_ASSERT_NOT_NULL(scope);
    lv_grad_dsc_t * g = lv_xml_component_get_grad(scope, "warm");
    TEST_ASSERT_NOT_NULL(g);

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_grad", NULL);
    helix_test_pump(30);

    /* Both spellings must land on the very same descriptor: the engine stores a
     * pointer into the scope, it does not copy the stops. */
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        g, lv_obj_get_style_bg_grad(ASSERT_NAMED(root, "via_style"), LV_PART_MAIN),
        "`bg_grad=\"warm\"` inside a <style> must resolve to the scope's descriptor");
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        g, lv_obj_get_style_bg_grad(ASSERT_NAMED(root, "via_inline"), LV_PART_MAIN),
        "inline `style_bg_grad=\"warm\"` must resolve to the same descriptor");
}

static const char STYLE_GRAD_OPA_XML[] =
    "<component>"
    "  <styles>"
    "    <style name=\"fade\" bg_main_opa=\"0\" bg_grad_opa=\"255\"/>"
    "  </styles>"
    "  <view extends=\"lv_obj\" name=\"fade_root\">"
    "    <lv_obj name=\"via_style\">"
    "      <style name=\"fade\"/>"
    "    </lv_obj>"
    "    <lv_obj name=\"via_inline\" style_bg_main_opa=\"20%\" style_bg_grad_opa=\"128\"/>"
    "  </view>"
    "</component>";

static void test_gradient_end_opacities_reach_the_widget_from_a_style_and_from_an_attribute(void)
{
    ASSERT_XML_REGISTERS("style_grad_opa", STYLE_GRAD_OPA_XML);

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_grad_opa", NULL);
    helix_test_pump(30);

    lv_obj_t * styled = ASSERT_NAMED(root, "via_style");
    TEST_ASSERT_EQUAL_UINT8(0, lv_obj_get_style_bg_main_opa(styled, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_UINT8(255, lv_obj_get_style_bg_grad_opa(styled, LV_PART_MAIN));

    /* Inline values take the same opa syntax as every other *_opa, percent included. */
    lv_obj_t * inline_obj = ASSERT_NAMED(root, "via_inline");
    TEST_ASSERT_EQUAL_UINT8(LV_OPA_20, lv_obj_get_style_bg_main_opa(inline_obj, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_UINT8(128, lv_obj_get_style_bg_grad_opa(inline_obj, LV_PART_MAIN));
}

/*===========================================================================
 * Failure paths
 *==========================================================================*/

/* A style owns its grid lists; the leak checker of the sanitize job reds this
 * case when the replaced list or the unregistered component's lists stay behind. */
static void test_grid_lists_are_freed_when_replaced_and_with_their_component(void)
{
    ASSERT_XML_REGISTERS("grid_owner",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"g\" grid_column_dsc_array=\"fr(3) fr(2)\" grid_row_dsc_array=\"10 20\"/>"
                         "    <style name=\"g\" grid_column_dsc_array=\"fr(1) 40 fr(1)\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\"/>"
                         "</component>");

    lv_xml_style_t * g = lv_xml_get_style_by_name(lv_xml_component_get_scope("grid_owner"), "g");
    TEST_ASSERT_NOT_NULL(g);
    const int32_t * cols = style_prop_ptr(g, LV_STYLE_GRID_COLUMN_DSC_ARRAY);
    const int32_t * rows = style_prop_ptr(g, LV_STYLE_GRID_ROW_DSC_ARRAY);
    TEST_ASSERT_EQUAL_INT32(40, cols[1]);
    TEST_ASSERT_EQUAL_INT32(LV_GRID_TEMPLATE_LAST, cols[3]);
    TEST_ASSERT_EQUAL_INT32(20, rows[1]);

    lv_xml_component_unregister("grid_owner");
}

/**
 * A `<style>` naming something that was never registered must warn and leave
 * the widget alone. Silently building a bare widget is how a typo'd style name
 * turns into "the theme looks wrong on one screen" three weeks later.
 */
static void test_style_reference_to_an_unregistered_name_warns_and_leaves_the_widget_bare(void)
{
    ASSERT_XML_REGISTERS("style_missing",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"exists\" radius=\"37\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"missing_root\">"
                         "    <lv_obj name=\"tgt\">"
                         "      <style name=\"never_registered\"/>"
                         "    </lv_obj>"
                         "  </view>"
                         "</component>");

    log_capture_start();
    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_missing", NULL);
    helix_test_pump(30);
    log_capture_stop();

    /* Two distinct messages: the lookup reports "not found", the applier
     * reports which reference could not be satisfied. */
    TEST_ASSERT_TRUE_MESSAGE(log_contains("No style found with never_registered name"),
                             "lv_xml_get_style_by_name() must report the miss");
    TEST_ASSERT_TRUE_MESSAGE(log_contains("`never_registered` style is not found"),
                             "lv_obj_xml_style_apply() must report the unsatisfied reference");

    /* The widget still exists and simply has no style applied. */
    lv_obj_t * tgt = ASSERT_NAMED(root, "tgt");
    ASSERT_STYLE_INT_NOT(tgt, LV_STYLE_RADIUS, LV_PART_MAIN, 37);
}

/**
 * Two `<style>` entries with the same name in one scope are ONE style that
 * accumulates properties, not two competing ones. A second entry may also
 * overwrite a property the first set.
 */
static void test_registering_the_same_style_name_twice_extends_the_first(void)
{
    ASSERT_XML_REGISTERS("style_extend",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"acc\" radius=\"37\" pad_top=\"11\"/>"
                         "    <style name=\"acc\" pad_top=\"19\" border_width=\"5\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"extend_root\">"
                         "    <lv_obj name=\"tgt\">"
                         "      <style name=\"acc\"/>"
                         "    </lv_obj>"
                         "  </view>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_extend");
    TEST_ASSERT_NOT_NULL(scope);

    /* Exactly one record, not two. */
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, lv_ll_get_len(&scope->style_ll),
                                     "a repeated style name must extend the existing record");

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "style_extend", NULL);
    helix_test_pump(30);
    lv_obj_t * tgt = ASSERT_NAMED(root, "tgt");

    ASSERT_STYLE_INT(tgt, LV_STYLE_RADIUS, LV_PART_MAIN, 37);       /* only the first set it */
    ASSERT_STYLE_INT(tgt, LV_STYLE_BORDER_WIDTH, LV_PART_MAIN, 5);  /* only the second set it */
    ASSERT_STYLE_INT(tgt, LV_STYLE_PAD_TOP, LV_PART_MAIN, 19);      /* the second overwrote it */
}

static void test_style_without_a_name_is_rejected_with_a_warning(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("style_noname",
                         "<component>"
                         "  <styles>"
                         "    <style radius=\"37\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"noname_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE(log_contains("'name' is missing from a style"));

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_noname");
    TEST_ASSERT_NOT_NULL(scope);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, lv_ll_get_len(&scope->style_ll),
                                     "a nameless <style> must not create a record");
}

static void test_unsupported_style_property_warns_and_the_rest_of_the_style_survives(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("style_badprop",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"mixed\" radius=\"37\" not_a_property=\"1\""
                         "           border_width=\"5\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"badprop_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE(log_contains("not_a_property style property is not supported"));

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_badprop");
    TEST_ASSERT_NOT_NULL(scope);
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "mixed");
    TEST_ASSERT_NOT_NULL(s);

    /* An unknown property is skipped, not fatal: the attributes on both sides
     * of it still made it into the style. */
    TEST_ASSERT_EQUAL_INT32(37, style_prop_num(s, LV_STYLE_RADIUS));
    TEST_ASSERT_EQUAL_INT32(5, style_prop_num(s, LV_STYLE_BORDER_WIDTH));

    /* `help` and `figma_node_id` are accepted-and-ignored, not "unsupported". */
    log_capture_start();
    ASSERT_XML_REGISTERS("style_meta",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"m\" help=\"a note\" figma_node_id=\"1:2\" radius=\"37\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"meta_root\"/>"
                         "</component>");
    log_capture_stop();
    TEST_ASSERT_FALSE_MESSAGE(log_contains("style property is not supported"),
                              "`help` and `figma_node_id` are documentation attributes, not properties");
}

/**
 * The literal value `remove` deletes the property from the style rather than
 * setting it, so a later `<style>` entry with the same name can subtract from
 * an earlier one. `pad_all="remove"` has to clear all four pad properties.
 */
static void test_remove_value_deletes_the_property_from_the_style(void)
{
    ASSERT_XML_REGISTERS("style_remove",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"r\" radius=\"37\" pad_all=\"11\" border_width=\"5\"/>"
                         "    <style name=\"r\" pad_all=\"remove\" radius=\"remove\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"remove_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_remove");
    TEST_ASSERT_NOT_NULL(scope);
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "r");
    TEST_ASSERT_NOT_NULL(s);

    TEST_ASSERT_FALSE_MESSAGE(style_has_prop(s, LV_STYLE_RADIUS),
                              "radius=\"remove\" must delete the property, not set it to 0");
    TEST_ASSERT_FALSE_MESSAGE(style_has_prop(s, LV_STYLE_PAD_LEFT),
                              "pad_all=\"remove\" must clear all four pad properties");
    TEST_ASSERT_FALSE(style_has_prop(s, LV_STYLE_PAD_RIGHT));
    TEST_ASSERT_FALSE(style_has_prop(s, LV_STYLE_PAD_TOP));
    TEST_ASSERT_FALSE(style_has_prop(s, LV_STYLE_PAD_BOTTOM));

    /* Untouched properties survive. */
    TEST_ASSERT_EQUAL_INT32(5, style_prop_num(s, LV_STYLE_BORDER_WIDTH));
}

/**
 * `#name` in a style property value is a const reference. It resolves against
 * the component's own consts first, then globals; an unresolvable one is
 * skipped with a warning that names the component AND the property, because
 * neither alone is enough to find it in a tree of any size.
 */
static void test_const_reference_in_a_style_property_resolves_and_reports_misses(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("style_const",
                         "<component>"
                         "  <consts>"
                         "    <int name=\"corner\" value=\"37\"/>"
                         "  </consts>"
                         "  <styles>"
                         "    <style name=\"c\" radius=\"#corner\" border_width=\"#no_such_const\""
                         "           pad_top=\"11\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"const_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE_MESSAGE(log_contains("Unknown const `#no_such_const`"),
                             "an unresolvable const must be reported");
    TEST_ASSERT_TRUE_MESSAGE(log_contains("style_const"),
                             "the warning must name the component it came from");
    TEST_ASSERT_TRUE_MESSAGE(log_contains("border_width"),
                             "the warning must name the property it came from");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_const");
    TEST_ASSERT_NOT_NULL(scope);
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "c");
    TEST_ASSERT_NOT_NULL(s);

    TEST_ASSERT_EQUAL_INT32_MESSAGE(37, style_prop_num(s, LV_STYLE_RADIUS),
                                    "a resolvable const must be substituted before parsing");
    TEST_ASSERT_FALSE_MESSAGE(style_has_prop(s, LV_STYLE_BORDER_WIDTH),
                              "an unresolvable const must skip the property, not set it to 0");
    TEST_ASSERT_EQUAL_INT32_MESSAGE(11, style_prop_num(s, LV_STYLE_PAD_TOP),
                                    "parsing must continue after a skipped property");
}

/*---------------------------------------------------------------------------
 * transform_pivot_x / transform_pivot_y percentages
 *
 * Both dispatch sites route every other percent-capable transform property
 * through lv_xml_to_size(), which is what turns a trailing `%` into
 * lv_pct(v); the pivot properties are covered separately here because a
 * plain lv_xml_atoi() stops at the `%` and silently yields a bare pixel
 * count instead.
 *--------------------------------------------------------------------------*/

static void test_transform_pivot_percent_and_plain_values_both_parse_in_a_style(void)
{
    ASSERT_XML_REGISTERS("style_pivot",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"pct\" transform_pivot_x=\"50%\" transform_pivot_y=\"50%\"/>"
                         "    <style name=\"px\" transform_pivot_x=\"12\" transform_pivot_y=\"12\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"pivot_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_pivot");
    lv_xml_style_t * pct = lv_xml_get_style_by_name(scope, "pct");
    lv_xml_style_t * px = lv_xml_get_style_by_name(scope, "px");
    TEST_ASSERT_NOT_NULL(pct);
    TEST_ASSERT_NOT_NULL(px);

    TEST_ASSERT_EQUAL_INT32_MESSAGE(lv_pct(50), style_prop_num(pct, LV_STYLE_TRANSFORM_PIVOT_X),
                                    "a `%` pivot must encode with lv_pct(), not land as raw pixels");
    TEST_ASSERT_EQUAL_INT32(lv_pct(50), style_prop_num(pct, LV_STYLE_TRANSFORM_PIVOT_Y));
    TEST_ASSERT_EQUAL_INT32(12, style_prop_num(px, LV_STYLE_TRANSFORM_PIVOT_X));
    TEST_ASSERT_EQUAL_INT32(12, style_prop_num(px, LV_STYLE_TRANSFORM_PIVOT_Y));
}

/** Same two values, through the inline `style_*` attribute dispatch in the obj parser. */
static void test_transform_pivot_percent_and_plain_values_both_parse_as_inline_attributes(void)
{
    ASSERT_XML_REGISTERS("obj_pivot",
                         "<component>"
                         "  <view extends=\"lv_obj\" name=\"obj_pivot_root\">"
                         "    <lv_obj name=\"pct_obj\" style_transform_pivot_x=\"50%\""
                         "            style_transform_pivot_y=\"50%\"/>"
                         "    <lv_obj name=\"px_obj\" style_transform_pivot_x=\"12\""
                         "            style_transform_pivot_y=\"12\"/>"
                         "  </view>"
                         "</component>");

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "obj_pivot", NULL);
    helix_test_pump(30);

    lv_obj_t * pct_obj = ASSERT_NAMED(root, "pct_obj");
    lv_obj_t * px_obj = ASSERT_NAMED(root, "px_obj");

    ASSERT_STYLE_INT(pct_obj, LV_STYLE_TRANSFORM_PIVOT_X, LV_PART_MAIN, lv_pct(50));
    ASSERT_STYLE_INT(pct_obj, LV_STYLE_TRANSFORM_PIVOT_Y, LV_PART_MAIN, lv_pct(50));
    ASSERT_STYLE_INT(px_obj, LV_STYLE_TRANSFORM_PIVOT_X, LV_PART_MAIN, 12);
    ASSERT_STYLE_INT(px_obj, LV_STYLE_TRANSFORM_PIVOT_Y, LV_PART_MAIN, 12);
}

/*---------------------------------------------------------------------------
 * text_leading_trim
 *
 * An enum property with one dispatch line in each of the two sites, the
 * `<style>` parser and the inline `style_*` attributes in the obj parser.
 *--------------------------------------------------------------------------*/

static void test_text_leading_trim_parses_in_a_style(void)
{
    ASSERT_XML_REGISTERS("style_trim",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"trim\" text_leading_trim=\"capital_baseline\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"trim_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("style_trim");
    lv_xml_style_t * trim = lv_xml_get_style_by_name(scope, "trim");
    TEST_ASSERT_NOT_NULL(trim);

    TEST_ASSERT_EQUAL_INT32(LV_TEXT_LEADING_TRIM_CAPITAL_BASELINE,
                            style_prop_num(trim, LV_STYLE_TEXT_LEADING_TRIM));
}

static void test_text_leading_trim_parses_as_an_inline_attribute(void)
{
    ASSERT_XML_REGISTERS("obj_trim",
                         "<component>"
                         "  <view extends=\"lv_obj\" name=\"obj_trim_root\">"
                         "    <lv_label name=\"trimmed\" text=\"x\" style_text_leading_trim=\"lower\"/>"
                         "  </view>"
                         "</component>");

    lv_obj_t * root = XML_CREATE(helix_test_env_screen(), "obj_trim", NULL);
    helix_test_pump(30);

    lv_obj_t * trimmed = ASSERT_NAMED(root, "trimmed");
    ASSERT_STYLE_INT(trimmed, LV_STYLE_TEXT_LEADING_TRIM, LV_PART_MAIN, LV_TEXT_LEADING_TRIM_LOWER);
}

/*---------------------------------------------------------------------------
 * transition_props/transition_duration/transition_easing/transition_delay
 *--------------------------------------------------------------------------*/

static void test_longhand_transition_builds_a_descriptor_on_the_style(void)
{
    ASSERT_XML_REGISTERS("trans_long",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition_props=\"opa|transform_scale_x\""
                         "           transition_duration=\"180\" transition_easing=\"ease_out\""
                         "           transition_delay=\"20\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"long_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_long");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    TEST_ASSERT_NOT_NULL(s);

    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_PTR(s->trans_dsc, d);
    TEST_ASSERT_EQUAL_UINT32(180, d->time);
    TEST_ASSERT_EQUAL_UINT32(20, d->delay);
    TEST_ASSERT_EQUAL_PTR(lv_anim_path_ease_out, d->path_xcb);

    TEST_ASSERT_EQUAL_INT(LV_STYLE_OPA, d->props[0]);
    TEST_ASSERT_EQUAL_INT(LV_STYLE_TRANSFORM_SCALE_X, d->props[1]);
    TEST_ASSERT_EQUAL_INT(0, d->props[2]);   /* NULL terminator LVGL scans for */
}

static void test_a_non_interpolatable_transition_prop_is_rejected_by_name(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("trans_bad",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition_props=\"opa|bg_image_src\""
                         "           transition_duration=\"100\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"bad_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE(log_contains("bg_image_src"));

    /* The whole transition is refused, not silently trimmed to the good half:
     * a partially applied transition would be a surprise at the call site. */
    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_bad");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_NULL(s->trans_dsc);
    TEST_ASSERT_FALSE(style_has_prop(s, LV_STYLE_TRANSITION));
}

static void test_re_registering_a_style_replaces_its_transition(void)
{
    ASSERT_XML_REGISTERS("trans_twice",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition_props=\"opa\" transition_duration=\"100\"/>"
                         "    <style name=\"t\" transition_props=\"opa\" transition_duration=\"250\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"twice_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_twice");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    TEST_ASSERT_NOT_NULL(s);

    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_PTR(s->trans_dsc, d);
    TEST_ASSERT_EQUAL_UINT32(250, d->time);
}

/*
 * A `<style>` element re-registering an existing name that does NOT mention any
 * transition attribute must leave that style's transition untouched: every
 * other property already follows this extend-not-replace contract (a second
 * element sets `radius` without repeating `transition_props` on purpose), and
 * transition is not exempt from it.
 */
static void test_re_registering_without_transition_attributes_preserves_the_existing_transition(void)
{
    ASSERT_XML_REGISTERS("trans_preserve",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition_props=\"opa\" transition_duration=\"140\"/>"
                         "    <style name=\"t\" radius=\"9\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"preserve_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_preserve");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    TEST_ASSERT_NOT_NULL(s);

    TEST_ASSERT_NOT_NULL_MESSAGE(s->trans_dsc,
                                 "an unrelated re-registration must not clear an existing transition");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_PTR(s->trans_dsc, d);
    TEST_ASSERT_EQUAL_UINT32(140, d->time);

    TEST_ASSERT_EQUAL_INT32_MESSAGE(9, style_prop_num(s, LV_STYLE_RADIUS),
                                    "the second element's own property must still land, "
                                    "proving the extend path actually ran");
}

/*
 * A re-registration that DOES touch a transition attribute but fails to
 * install a new transition (no `transition_props`, or a bad one) must leave
 * the style in whichever state it was already in - never neither the old
 * transition nor a new one.
 */
static void test_re_registering_with_only_duration_leaves_the_original_transition_intact(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("trans_reextend_noprops",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"noprops_style\" transition_props=\"opa\""
                         "           transition_duration=\"140\"/>"
                         "    <style name=\"noprops_style\" transition_duration=\"250\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"reextend_noprops_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE_MESSAGE(log_contains("noprops_style"),
                             "a transition_duration given with no transition_props must warn, "
                             "naming the style");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_reextend_noprops");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "noprops_style");
    TEST_ASSERT_NOT_NULL(s);

    TEST_ASSERT_NOT_NULL_MESSAGE(s->trans_dsc,
                                 "a failed re-registration must not destroy the original transition");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_PTR(s->trans_dsc, d);
    TEST_ASSERT_EQUAL_UINT32(140, d->time);
}

static void test_re_registering_with_a_bad_property_leaves_the_original_transition_intact(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("trans_reextend_badprop",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition_props=\"opa\" transition_duration=\"140\"/>"
                         "    <style name=\"t\" transition_props=\"opa|bg_image_src\" transition_duration=\"999\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"reextend_badprop_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE(log_contains("bg_image_src"));

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_reextend_badprop");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    TEST_ASSERT_NOT_NULL(s);

    TEST_ASSERT_NOT_NULL_MESSAGE(s->trans_dsc,
                                 "a failed re-registration must not destroy the original transition");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_PTR(s->trans_dsc, d);
    TEST_ASSERT_EQUAL_UINT32(140, d->time);
}

/*
 * An unrecognised `transition_easing` must warn and refuse that field alone,
 * the same as the shorthand already does for the same typo - not silently
 * store NULL and clobber a valid easing a shorthand on the same element
 * already supplied.
 */
static void test_longhand_transition_with_an_unrecognised_easing_warns_and_falls_back_to_the_shorthand(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("trans_easing_bad",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa 200ms ease_out\""
                         "           transition_easing=\"sideways\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"easing_bad_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE_MESSAGE(log_contains("sideways"),
                             "an unrecognised transition_easing must warn, naming the bad value");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_easing_bad");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    TEST_ASSERT_NOT_NULL(s);

    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(lv_anim_path_ease_out, d->path_xcb,
                                  "a refused longhand easing must not clobber a valid easing "
                                  "the shorthand on the same element already supplied");
}

/*---------------------------------------------------------------------------
 * transition_duration / transition_delay validation
 *
 * Each case pairs an invalid longhand value with a valid shorthand on the
 * same element: the shorthand's field must survive untouched, which only
 * happens if the invalid longhand is refused rather than silently installed
 * (as 0, or wrapped from a negative, or truncated at the first non-digit).
 *--------------------------------------------------------------------------*/

/** `0.2s` is how a web developer writes a duration; this dialect's are in ms. */
static void test_a_duration_written_in_seconds_warns_and_is_refused(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("trans_duration_seconds",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa 300ms\""
                         "           transition_duration=\"0.2s\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"duration_seconds_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE_MESSAGE(log_contains("milliseconds"),
                             "a seconds-style duration must warn that durations are in ms");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_duration_seconds");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(300, d->time,
                                     "a refused duration must fall back to the shorthand's, "
                                     "not silently become 0");
}

static void test_a_negative_delay_warns_and_is_refused(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("trans_delay_negative",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa 100ms ease_out 40ms\""
                         "           transition_delay=\"-50\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"delay_negative_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE_MESSAGE(log_contains("negative"),
                             "a negative delay must warn rather than wrap to a huge unsigned value");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_delay_negative");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(40, d->delay,
                                     "a refused delay must fall back to the shorthand's, "
                                     "not wrap to roughly 4.29e9ms");
}

static void test_a_non_numeric_duration_warns_and_is_refused(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("trans_duration_nonnumeric",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa 150ms\""
                         "           transition_duration=\"abc\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"duration_nonnumeric_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE_MESSAGE(log_contains("abc"),
                             "a non-numeric duration must warn, naming the bad value");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_duration_nonnumeric");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_UINT32(150, d->time);
}

/*---------------------------------------------------------------------------
 * transition_props separators
 *--------------------------------------------------------------------------*/

/** `,` (and surrounding whitespace) must work the same as `|`. */
static void test_transition_props_accepts_commas_as_well_as_pipes(void)
{
    ASSERT_XML_REGISTERS("trans_comma",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition_props=\"opa, transform_scale_x\""
                         "           transition_duration=\"180\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"comma_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_comma");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);

    TEST_ASSERT_EQUAL_INT(LV_STYLE_OPA, d->props[0]);
    TEST_ASSERT_EQUAL_INT(LV_STYLE_TRANSFORM_SCALE_X, d->props[1]);
    TEST_ASSERT_EQUAL_INT(0, d->props[2]);
}

/*---------------------------------------------------------------------------
 * transition (CSS-style shorthand)
 *--------------------------------------------------------------------------*/

static void test_shorthand_transition_parses_props_duration_easing_and_delay(void)
{
    ASSERT_XML_REGISTERS("trans_short",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa|transform_scale_x 200ms ease_out 30ms\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"short_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_short");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);

    TEST_ASSERT_EQUAL_UINT32(200, d->time);
    TEST_ASSERT_EQUAL_UINT32(30, d->delay);
    TEST_ASSERT_EQUAL_PTR(lv_anim_path_ease_out, d->path_xcb);
    TEST_ASSERT_EQUAL_INT(LV_STYLE_OPA, d->props[0]);
    TEST_ASSERT_EQUAL_INT(LV_STYLE_TRANSFORM_SCALE_X, d->props[1]);
    TEST_ASSERT_EQUAL_INT(0, d->props[2]);
}

static void test_shorthand_defaults_easing_to_linear_and_delay_to_zero(void)
{
    ASSERT_XML_REGISTERS("trans_short_min",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa 90\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"short_min_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_short_min");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);

    TEST_ASSERT_EQUAL_UINT32(90, d->time);
    TEST_ASSERT_EQUAL_UINT32(0, d->delay);
    TEST_ASSERT_EQUAL_PTR(lv_anim_path_linear, d->path_xcb);
}

/*
 * Attribute order in XML is not dependable, so precedence between the two
 * spellings is stated as a rule, not an accident of iteration: each longhand
 * field wins over the matching shorthand field, whichever attribute the
 * parser reaches first. Both orderings of the same two attributes must land
 * on the identical result.
 */
static void test_longhand_overrides_the_matching_shorthand_field(void)
{
    ASSERT_XML_REGISTERS("trans_mixed",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa 200ms ease_out\""
                         "           transition_duration=\"55\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"mixed_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_mixed");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);

    TEST_ASSERT_EQUAL_UINT32(55, d->time);
    TEST_ASSERT_EQUAL_PTR(lv_anim_path_ease_out, d->path_xcb);   /* untouched half survives */
}

static void test_longhand_overrides_the_matching_shorthand_field_regardless_of_attribute_order(void)
{
    ASSERT_XML_REGISTERS("trans_mixed_reordered",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition_duration=\"55\""
                         "           transition=\"opa 200ms ease_out\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"mixed_reordered_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_mixed_reordered");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);

    TEST_ASSERT_EQUAL_UINT32(55, d->time);
    TEST_ASSERT_EQUAL_PTR(lv_anim_path_ease_out, d->path_xcb);
}

/*
 * A token that is neither a recognised easing name nor a number cannot be
 * placed anywhere in the grammar, so the whole shorthand is refused rather
 * than guessing which field it meant - the same "leave what was there alone"
 * contract the longhand failure paths already keep.
 */
static void test_shorthand_with_an_unrecognised_third_token_warns_and_is_refused(void)
{
    log_capture_start();
    ASSERT_XML_REGISTERS("trans_short_bad",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition_props=\"opa\" transition_duration=\"140\"/>"
                         "    <style name=\"t\" transition=\"opa 90 sideways\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"short_bad_root\"/>"
                         "</component>");
    log_capture_stop();

    TEST_ASSERT_TRUE(log_contains("sideways"));

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_short_bad");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    TEST_ASSERT_NOT_NULL_MESSAGE(s->trans_dsc,
                                 "a refused shorthand must not destroy the original transition");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_UINT32(140, d->time);
}

static void test_clearing_a_transition_removes_the_property_and_is_idempotent(void)
{
    ASSERT_XML_REGISTERS("trans_clear",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition_props=\"opa\" transition_duration=\"120\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"clear_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_clear");
    TEST_ASSERT_NOT_NULL(scope);
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_NOT_NULL(s->trans_dsc);
    TEST_ASSERT_TRUE(style_has_prop(s, LV_STYLE_TRANSITION));

    lv_xml_style_transition_clear(s);
    TEST_ASSERT_NULL(s->trans_dsc);
    TEST_ASSERT_NULL(s->trans_props);
    TEST_ASSERT_FALSE(style_has_prop(s, LV_STYLE_TRANSITION));

    /* A second clear must not double free. */
    lv_xml_style_transition_clear(s);
    TEST_ASSERT_NULL(s->trans_dsc);
}

/*===========================================================================
 * Global transition scale
 *==========================================================================*/

static void test_transition_scale_retimes_registered_descriptors_without_compounding(void)
{
    ASSERT_XML_REGISTERS("trans_scale",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa 200ms\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"scale_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_scale");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_UINT32(200, d->time);

    lv_xml_set_transition_scale(128);            /* half speed */
    TEST_ASSERT_EQUAL_UINT32(100, d->time);

    /* Scaling reads the authored value, so applying a second scale does not
     * compound onto the first. */
    lv_xml_set_transition_scale(64);
    TEST_ASSERT_EQUAL_UINT32(50, d->time);

    lv_xml_set_transition_scale(0);              /* motion off */
    TEST_ASSERT_EQUAL_UINT32(0, d->time);

    lv_xml_set_transition_scale(256);            /* restored */
    TEST_ASSERT_EQUAL_UINT32(200, d->time);
}

static void test_a_style_registered_after_the_scale_is_set_is_born_scaled(void)
{
    lv_xml_set_transition_scale(0);

    ASSERT_XML_REGISTERS("trans_late",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa 300ms\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"late_root\"/>"
                         "</component>");

    lv_xml_component_scope_t * scope = lv_xml_component_get_scope("trans_late");
    lv_xml_style_t * s = lv_xml_get_style_by_name(scope, "t");
    const lv_style_transition_dsc_t * d = style_prop_ptr(s, LV_STYLE_TRANSITION);

    TEST_ASSERT_EQUAL_UINT32(0, d->time);
    TEST_ASSERT_EQUAL_UINT32(300, s->trans_authored_time);

    lv_xml_set_transition_scale(256);
}

/*
 * A scope retired while one of its styles is still borrowed by another
 * scope's widget moves onto `pending_free_scope_ll`, out of the live
 * registry but still backing that widget's lv_style_t storage. A scale
 * change must retime its descriptors there too - that second list is the
 * entire justification for not maintaining a separate descriptor registry.
 */
static void test_scale_change_retimes_a_retired_scope_with_borrowed_styles(void)
{
    ASSERT_XML_REGISTERS("trans_a5_donor",
                         "<component>"
                         "  <styles>"
                         "    <style name=\"t\" transition=\"opa 200ms\"/>"
                         "  </styles>"
                         "  <view extends=\"lv_obj\" name=\"donor_root\"/>"
                         "</component>");

    ASSERT_XML_REGISTERS("trans_a5_borrower",
                         "<component>"
                         "  <view extends=\"lv_obj\" name=\"borrower_root\">"
                         "    <lv_obj name=\"borrower_child\">"
                         "      <style name=\"trans_a5_donor.t\"/>"
                         "    </lv_obj>"
                         "  </view>"
                         "</component>");

    lv_obj_t * borrower_root = XML_CREATE(helix_test_env_screen(), "trans_a5_borrower", NULL);
    helix_test_pump(30);

    lv_xml_component_scope_t * donor_scope = lv_xml_component_get_scope("trans_a5_donor");
    TEST_ASSERT_NOT_NULL(donor_scope);
    TEST_ASSERT_TRUE_MESSAGE(donor_scope->styles_borrowed,
                             "the borrower's dotted style reference must mark the donor scope borrowed");

    lv_xml_style_t * donor_style = lv_xml_get_style_by_name(donor_scope, "t");
    TEST_ASSERT_NOT_NULL(donor_style);
    const lv_style_transition_dsc_t * d = style_prop_ptr(donor_style, LV_STYLE_TRANSITION);
    TEST_ASSERT_EQUAL_UINT32(200, d->time);

    /* borrower_child still points at donor_style's lv_style_t storage, so this
     * must retire the donor scope onto the pending-free list rather than free
     * it outright. */
    lv_xml_component_unregister("trans_a5_donor");
    TEST_ASSERT_NULL_MESSAGE(lv_xml_component_get_scope("trans_a5_donor"),
                             "a retired scope must leave the live, findable registry");

    lv_xml_set_transition_scale(128);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(100, d->time,
                                     "a scale change must retime a retired scope's descriptors "
                                     "too, not just those still in the live registry");

    lv_xml_set_transition_scale(256);
}

/*---------------------------------------------------------------------------
 * main
 *--------------------------------------------------------------------------*/

int main(void)
{
    UNITY_BEGIN();

    RUN_TEST(test_style_from_a_styles_block_lands_on_the_referencing_widget);

    RUN_TEST(test_get_style_by_name_resolves_plain_and_component_qualified_names);
    RUN_TEST(test_get_style_by_name_warns_and_returns_null_for_unknown_names);
    RUN_TEST(test_get_style_by_name_falls_back_to_the_globals_scope);

    RUN_TEST(test_style_string_process_splits_the_name_from_state_and_part_tokens);
    RUN_TEST(test_style_string_process_reports_an_unknown_selector_token);
    RUN_TEST(test_the_zero_valued_tokens_default_and_main_do_not_warn);

    RUN_TEST(test_parts_attribute_applies_one_style_to_every_named_part);
    RUN_TEST(test_plain_style_element_honours_the_parts_attribute);
    RUN_TEST(test_plain_style_parts_carry_the_state_bits_from_the_selector_attribute);
    RUN_TEST(test_plain_style_without_parts_still_uses_the_selector_alone);
    RUN_TEST(test_selector_attribute_scopes_a_style_to_a_single_part);
    RUN_TEST(test_state_qualified_style_applies_only_in_that_state);
    RUN_TEST(test_inline_style_attribute_with_a_state_suffix_applies_only_in_that_state);

    RUN_TEST(test_inline_token_and_literal_colors_are_both_authored);
    RUN_TEST(test_inline_token_color_with_a_state_suffix_is_recorded_with_its_selector);
    RUN_TEST(test_reapply_after_a_const_change_updates_every_recorded_color);
    RUN_TEST(test_reapply_leaves_a_color_changed_after_creation_alone);
    RUN_TEST(test_token_color_record_is_freed_with_its_object);
    RUN_TEST(test_token_color_on_a_label_is_recorded_through_the_obj_apply_chain);
    RUN_TEST(test_a_later_inline_write_replaces_the_record);
    RUN_TEST(test_literal_colors_are_authored_and_reapply_leaves_them);
    RUN_TEST(test_a_color_passed_through_a_component_prop_keeps_its_token);
    RUN_TEST(test_a_prop_token_color_in_a_rebuilt_if_body_resolves_fresh_and_stays_a_token);
    RUN_TEST(test_a_component_style_token_color_follows_a_const_change);
    RUN_TEST(test_a_component_style_token_length_follows_a_const_change);
    RUN_TEST(test_a_reapplied_length_const_reads_with_its_registration_parser);
    RUN_TEST(test_re_registering_a_style_property_as_a_literal_drops_its_token);
    RUN_TEST(test_style_token_reapply_reports_once_however_many_styles_changed);
    RUN_TEST(test_token_color_on_a_component_instance_tag_is_recorded_and_reapplied);
    RUN_TEST(test_many_props_sharing_one_token_on_one_element_all_record_and_reapply);
    RUN_TEST(test_a_component_local_const_shadowing_a_global_is_kept_as_a_literal);

    RUN_TEST(test_inline_style_attribute_outranks_a_style_element);
    RUN_TEST(test_inline_style_attribute_outranks_a_bound_style);

    RUN_TEST(test_an_empty_subject_style_binding_installs_nothing);

    RUN_TEST(test_gradient_declared_in_a_component_scope_is_resolvable_by_name);
    RUN_TEST(test_gradient_reference_reaches_the_widget_from_a_style_and_from_an_attribute);
    RUN_TEST(test_gradient_end_opacities_reach_the_widget_from_a_style_and_from_an_attribute);

    RUN_TEST(test_grid_lists_are_freed_when_replaced_and_with_their_component);
    RUN_TEST(test_style_reference_to_an_unregistered_name_warns_and_leaves_the_widget_bare);
    RUN_TEST(test_registering_the_same_style_name_twice_extends_the_first);
    RUN_TEST(test_style_without_a_name_is_rejected_with_a_warning);
    RUN_TEST(test_unsupported_style_property_warns_and_the_rest_of_the_style_survives);
    RUN_TEST(test_remove_value_deletes_the_property_from_the_style);
    RUN_TEST(test_const_reference_in_a_style_property_resolves_and_reports_misses);

    RUN_TEST(test_transform_pivot_percent_and_plain_values_both_parse_in_a_style);
    RUN_TEST(test_transform_pivot_percent_and_plain_values_both_parse_as_inline_attributes);

    RUN_TEST(test_text_leading_trim_parses_in_a_style);
    RUN_TEST(test_text_leading_trim_parses_as_an_inline_attribute);

    RUN_TEST(test_longhand_transition_builds_a_descriptor_on_the_style);
    RUN_TEST(test_a_non_interpolatable_transition_prop_is_rejected_by_name);
    RUN_TEST(test_re_registering_a_style_replaces_its_transition);
    RUN_TEST(test_re_registering_without_transition_attributes_preserves_the_existing_transition);
    RUN_TEST(test_re_registering_with_only_duration_leaves_the_original_transition_intact);
    RUN_TEST(test_re_registering_with_a_bad_property_leaves_the_original_transition_intact);
    RUN_TEST(test_longhand_transition_with_an_unrecognised_easing_warns_and_falls_back_to_the_shorthand);

    RUN_TEST(test_a_duration_written_in_seconds_warns_and_is_refused);
    RUN_TEST(test_a_negative_delay_warns_and_is_refused);
    RUN_TEST(test_a_non_numeric_duration_warns_and_is_refused);

    RUN_TEST(test_transition_props_accepts_commas_as_well_as_pipes);

    RUN_TEST(test_shorthand_transition_parses_props_duration_easing_and_delay);
    RUN_TEST(test_shorthand_defaults_easing_to_linear_and_delay_to_zero);
    RUN_TEST(test_longhand_overrides_the_matching_shorthand_field);
    RUN_TEST(test_longhand_overrides_the_matching_shorthand_field_regardless_of_attribute_order);
    RUN_TEST(test_shorthand_with_an_unrecognised_third_token_warns_and_is_refused);

    RUN_TEST(test_clearing_a_transition_removes_the_property_and_is_idempotent);

    RUN_TEST(test_transition_scale_retimes_registered_descriptors_without_compounding);
    RUN_TEST(test_a_style_registered_after_the_scale_is_set_is_born_scaled);
    RUN_TEST(test_scale_change_retimes_a_retired_scope_with_borrowed_styles);

    return UNITY_END();
}
