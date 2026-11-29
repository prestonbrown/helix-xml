/**
 * @file test_strict_bindings.c
 *
 * Strict bindings (lv_xml_strict.h): an XML reference to a subject or event
 * callback that is not registered when the XML is parsed is reported with the
 * component, element and attribute that wrote it, and counted. With the switch
 * off the engine logs exactly what it always has and counts nothing.
 *
 * Each test sets the switch and the callback itself and tearDown() puts both
 * back, because they survive lv_xml_deinit() by design.
 *
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 356C LLC
 */

#include "helpers/helix_test_env.h"
#include "helpers/helix_log_capture.h"
#include "helpers/xml_assert.h"
#include "xml/lv_xml_strict_private.h"

/*---------------------------------------------------------------------------
 * Recording callback
 *--------------------------------------------------------------------------*/

#define MAX_SEEN 8

typedef struct {
    lv_xml_unresolved_kind_t kind;
    char component[64];
    char element[64];
    char attribute[64];
    char value[64];
    char name[64];
} seen_t;

static seen_t seen[MAX_SEEN];
static uint32_t seen_count;

static void copy_str(char * dst, const char * src)
{
    lv_strlcpy(dst, src ? src : "(null)", 64);
}

static bool record_cb(const lv_xml_unresolved_t * info, void * user_data)
{
    TEST_ASSERT_EQUAL_PTR(&seen_count, user_data);
    if(seen_count >= MAX_SEEN) return true;
    seen_t * s = &seen[seen_count++];
    s->kind = info->kind;
    copy_str(s->component, info->component);
    copy_str(s->element, info->element);
    copy_str(s->attribute, info->attribute);
    copy_str(s->value, info->value);
    copy_str(s->name, info->name);
    return true;
}

static bool declining_cb(const lv_xml_unresolved_t * info, void * user_data)
{
    LV_UNUSED(info);
    LV_UNUSED(user_data);
    seen_count++;
    return false;
}

static void strict_on_recording(void)
{
    seen_count = 0;
    lv_xml_set_strict(true);
    lv_xml_set_unresolved_cb(record_cb, &seen_count);
    lv_xml_reset_unresolved_count();
}

static void noop_cb(lv_event_t * e)
{
    LV_UNUSED(e);
}

void setUp(void)
{
    helix_test_env_setup();
    seen_count = 0;
}

void tearDown(void)
{
    log_capture_stop();
    lv_xml_set_strict(LV_XML_STRICT_BINDINGS_DEFAULT);
    lv_xml_set_unresolved_cb(NULL, NULL);
    lv_xml_reset_unresolved_count();
    helix_test_env_teardown();
}

/*---------------------------------------------------------------------------
 * Fixtures
 *--------------------------------------------------------------------------*/

static const char * LABEL_XML =
    "<component>"
    "  <view extends=\"lv_obj\">"
    "    <lv_label name=\"status\" bind_text=\"strict_status\"/>"
    "  </view>"
    "</component>";

static const char * BUTTON_XML =
    "<component>"
    "  <view extends=\"lv_obj\">"
    "    <lv_button name=\"go\">"
    "      <event_cb trigger=\"clicked\" callback=\"strict_on_go\"/>"
    "    </lv_button>"
    "  </view>"
    "</component>";

static const char * PROP_XML =
    "<component>"
    "  <api><prop name=\"src\" type=\"string\" default=\"\"/></api>"
    "  <view extends=\"lv_obj\">"
    "    <lv_label bind_text=\"$src\"/>"
    "  </view>"
    "</component>";

/* strict_a is declared, strict_b is not. */
static const char * COND_A_XML =
    "<component>"
    "  <subjects><subject name=\"strict_a\" type=\"int\" value=\"0\"/></subjects>"
    "  <view extends=\"lv_obj\">"
    "    <lv_obj name=\"box\">"
    "      <bind_flag_if cond=\"strict_a gt 0 or strict_b\" flag=\"hidden\"/>"
    "    </lv_obj>"
    "  </view>"
    "</component>";

/* Every name it uses is declared in its own scope. */
static const char * RESOLVED_XML =
    "<component>"
    "  <subjects>"
    "    <subject name=\"strict_status\" type=\"string\" value=\"ok\"/>"
    "    <subject name=\"strict_a\" type=\"int\" value=\"0\"/>"
    "    <subject name=\"strict_b\" type=\"int\" value=\"0\"/>"
    "  </subjects>"
    "  <view extends=\"lv_obj\">"
    "    <lv_label name=\"status\" bind_text=\"strict_status\"/>"
    "    <lv_obj name=\"box\">"
    "      <bind_flag_if cond=\"strict_a gt 0 or strict_b\" flag=\"hidden\"/>"
    "    </lv_obj>"
    "  </view>"
    "</component>";

/*---------------------------------------------------------------------------
 * Tests
 *--------------------------------------------------------------------------*/

/** A bind_text naming nothing is one report that says where it came from. */
static void test_unresolved_subject_is_reported_with_its_origin(void)
{
    ASSERT_XML_REGISTERS("strict_label", LABEL_XML);
    strict_on_recording();
    log_capture_start();

    XML_CREATE(helix_test_env_screen(), "strict_label", NULL);

    TEST_ASSERT_EQUAL_UINT32(1, lv_xml_get_unresolved_count());
    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_INT(LV_XML_UNRESOLVED_SUBJECT, seen[0].kind);
    TEST_ASSERT_EQUAL_STRING("strict_label", seen[0].component);
    TEST_ASSERT_EQUAL_STRING("lv_label", seen[0].element);
    TEST_ASSERT_EQUAL_STRING("bind_text", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_status", seen[0].value);
    TEST_ASSERT_EQUAL_STRING("strict_status", seen[0].name);
    /* The report replaces the engine's anonymous warning. */
    TEST_ASSERT_FALSE(log_contains("No subject was found"));
}

/** An event_cb naming an unregistered callback is reported as a callback. */
static void test_unresolved_callback_is_reported_with_its_origin(void)
{
    ASSERT_XML_REGISTERS("strict_button", BUTTON_XML);
    strict_on_recording();
    log_capture_start();

    XML_CREATE(helix_test_env_screen(), "strict_button", NULL);

    TEST_ASSERT_EQUAL_UINT32(1, lv_xml_get_unresolved_count());
    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_INT(LV_XML_UNRESOLVED_EVENT_CB, seen[0].kind);
    TEST_ASSERT_EQUAL_STRING("strict_button", seen[0].component);
    TEST_ASSERT_EQUAL_STRING("event_cb", seen[0].element);
    TEST_ASSERT_EQUAL_STRING("callback", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_on_go", seen[0].name);
    TEST_ASSERT_FALSE(log_contains("No event was found"));
}

/** Registered names report nothing and leave the count at zero. */
static void test_resolved_references_report_nothing(void)
{
    lv_xml_register_event_cb(NULL, "strict_on_go", noop_cb);
    ASSERT_XML_REGISTERS("strict_resolved", RESOLVED_XML);
    ASSERT_XML_REGISTERS("strict_button", BUTTON_XML);
    strict_on_recording();
    log_capture_start();

    lv_obj_t * screen = helix_test_env_screen();
    XML_CREATE(screen, "strict_resolved", NULL);
    XML_CREATE(screen, "strict_button", NULL);

    TEST_ASSERT_EQUAL_UINT32(0, lv_xml_get_unresolved_count());
    TEST_ASSERT_EQUAL_UINT32(0, seen_count);
    TEST_ASSERT_FALSE(log_contains("Unresolved"));
    TEST_ASSERT_FALSE(log_contains("No subject was found"));
    TEST_ASSERT_FALSE(log_contains("No event was found"));
}

/** A name that reaches an attribute through a `$prop` is judged by its value. */
static void test_name_passed_through_a_prop_is_reported(void)
{
    ASSERT_XML_REGISTERS("strict_prop", PROP_XML);
    strict_on_recording();

    const char * attrs[] = {"src", "strict_from_caller", NULL};
    XML_CREATE(helix_test_env_screen(), "strict_prop", attrs);

    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_STRING("strict_prop", seen[0].component);
    TEST_ASSERT_EQUAL_STRING("bind_text", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_from_caller", seen[0].name);
}

/** Each missing operand of an expression is its own report, against `cond`. */
static void test_expression_operands_are_reported_one_by_one(void)
{
    ASSERT_XML_REGISTERS("strict_cond", COND_A_XML);
    strict_on_recording();

    XML_CREATE(helix_test_env_screen(), "strict_cond", NULL);

    TEST_ASSERT_EQUAL_UINT32(1, lv_xml_get_unresolved_count());
    TEST_ASSERT_EQUAL_STRING("bind_flag_if", seen[0].element);
    TEST_ASSERT_EQUAL_STRING("cond", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_b", seen[0].name);
}

/** A nested instance reports against its own component, and the parse that
 *  contains it reports against the outer one again once it returns. */
static void test_nested_instance_reports_against_each_scope(void)
{
    ASSERT_XML_REGISTERS("strict_label", LABEL_XML);
    ASSERT_XML_REGISTERS("strict_outer",
                         "<component>"
                         "  <view extends=\"lv_obj\">"
                         "    <strict_label/>"
                         "    <lv_label bind_text=\"strict_outer_text\"/>"
                         "  </view>"
                         "</component>");
    strict_on_recording();

    XML_CREATE(helix_test_env_screen(), "strict_outer", NULL);

    TEST_ASSERT_EQUAL_UINT32(2, seen_count);
    TEST_ASSERT_EQUAL_STRING("strict_label", seen[0].component);
    TEST_ASSERT_EQUAL_STRING("strict_status", seen[0].name);
    TEST_ASSERT_EQUAL_STRING("strict_outer", seen[1].component);
    TEST_ASSERT_EQUAL_STRING("strict_outer_text", seen[1].name);
}

/** A <subject_expr> operand is judged when the component is registered. */
static void test_subject_expr_operand_is_reported_at_registration(void)
{
    strict_on_recording();

    lv_xml_register_component_from_data("strict_derived",
                                        "<component>"
                                        "  <subjects>"
                                        "    <subject_expr name=\"strict_alarm\" expr=\"strict_err or 0\"/>"
                                        "  </subjects>"
                                        "  <view extends=\"lv_obj\"/>"
                                        "</component>");

    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_STRING("strict_derived", seen[0].component);
    TEST_ASSERT_EQUAL_STRING("subject_expr", seen[0].element);
    TEST_ASSERT_EQUAL_STRING("expr", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_err", seen[0].name);
}

/** An unresolved <repeat count=> is judged when the body is closed. */
static void test_repeat_count_subject_is_reported(void)
{
    ASSERT_XML_REGISTERS("strict_repeat",
                         "<component><view extends=\"lv_obj\">"
                         "  <repeat count=\"strict_rows\"><lv_obj/></repeat>"
                         "</view></component>");
    strict_on_recording();

    XML_CREATE(helix_test_env_screen(), "strict_repeat", NULL);

    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_STRING("strict_repeat", seen[0].component);
    TEST_ASSERT_EQUAL_STRING("repeat", seen[0].element);
    TEST_ASSERT_EQUAL_STRING("count", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_rows", seen[0].name);
}

/** An unresolved operand of <if cond=> is judged when the body is closed. */
static void test_if_cond_operand_is_reported(void)
{
    ASSERT_XML_REGISTERS("strict_if",
                         "<component><view extends=\"lv_obj\">"
                         "  <if cond=\"strict_mode gt 0\"><lv_obj/></if>"
                         "</view></component>");
    strict_on_recording();

    XML_CREATE(helix_test_env_screen(), "strict_if", NULL);

    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_STRING("strict_if", seen[0].component);
    TEST_ASSERT_EQUAL_STRING("if", seen[0].element);
    TEST_ASSERT_EQUAL_STRING("cond", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_mode", seen[0].name);
}

/** lv_xml_create() of a bare widget judges the attributes C++ passed. */
static void test_direct_widget_create_is_reported(void)
{
    strict_on_recording();

    const char * attrs[] = {"bind_text", "strict_direct", NULL};
    lv_obj_t * label = lv_xml_create(helix_test_env_screen(), "lv_label", attrs);

    TEST_ASSERT_NOT_NULL(label);
    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_STRING("?", seen[0].component);
    TEST_ASSERT_EQUAL_STRING("lv_label", seen[0].element);
    TEST_ASSERT_EQUAL_STRING("bind_text", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_direct", seen[0].name);
}

static const char * PLAIN_XML =
    "<component><view extends=\"lv_obj\"/></component>";

/** An attribute at a component's instance site is judged against the instance,
 *  whether C++ or another component's XML placed it. */
static void test_instance_site_attribute_is_reported(void)
{
    ASSERT_XML_REGISTERS("strict_plain", PLAIN_XML);
    ASSERT_XML_REGISTERS("strict_host",
                         "<component><view extends=\"lv_obj\">"
                         "  <strict_plain bind_checked=\"strict_from_host\"/>"
                         "</view></component>");
    strict_on_recording();

    const char * attrs[] = {"bind_checked", "strict_from_cpp", NULL};
    XML_CREATE(helix_test_env_screen(), "strict_plain", attrs);
    XML_CREATE(helix_test_env_screen(), "strict_host", NULL);

    TEST_ASSERT_EQUAL_UINT32(2, seen_count);
    TEST_ASSERT_EQUAL_STRING("strict_plain", seen[0].element);
    TEST_ASSERT_EQUAL_STRING("bind_checked", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_from_cpp", seen[0].name);
    TEST_ASSERT_EQUAL_STRING("strict_host", seen[1].component);
    TEST_ASSERT_EQUAL_STRING("strict_plain", seen[1].element);
    TEST_ASSERT_EQUAL_STRING("bind_checked", seen[1].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_from_host", seen[1].name);
}

/** A nested instance whose view fails to parse hands the active parse back to
 *  its host, so the host's next miss still names the host. The entity is
 *  declared in the registering document's DTD, which the stored view fragment
 *  does not carry, so the fragment fails on its own. */
static void test_failed_nested_parse_restores_the_host(void)
{
    TEST_ASSERT_EQUAL_INT(LV_RESULT_OK,
                          lv_xml_register_component_from_data(
                              "strict_broken",
                              "<!DOCTYPE component [<!ENTITY greeting \"Hello\">]>"
                              "<component><view extends=\"lv_obj\">"
                              "<lv_label text=\"&greeting;\"/>"
                              "</view></component>"));
    ASSERT_XML_REGISTERS("strict_survivor",
                         "<component><view extends=\"lv_obj\">"
                         "  <strict_broken/>"
                         "  <lv_label bind_text=\"strict_after_broken\"/>"
                         "</view></component>");
    strict_on_recording();

    XML_CREATE(helix_test_env_screen(), "strict_survivor", NULL);

    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_STRING("strict_survivor", seen[0].component);
    TEST_ASSERT_EQUAL_STRING("lv_label", seen[0].element);
    TEST_ASSERT_EQUAL_STRING("strict_after_broken", seen[0].name);
}

/** A callback that declines the report gets the engine's ERROR line instead. */
static void test_declining_callback_falls_back_to_the_error_line(void)
{
    ASSERT_XML_REGISTERS("strict_label", LABEL_XML);
    seen_count = 0;
    lv_xml_set_strict(true);
    lv_xml_set_unresolved_cb(declining_cb, NULL);
    lv_xml_reset_unresolved_count();
    log_capture_start();

    XML_CREATE(helix_test_env_screen(), "strict_label", NULL);

    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_UINT32(1, lv_xml_get_unresolved_count());
    TEST_ASSERT_TRUE(log_contains("Unresolved subject `strict_status`"));
}

/** Of several attributes naming the missing name inside an expression, the
 *  first one is blamed. Driven through the engine-side entry point because no
 *  built-in element resolves one name from two expression attributes. */
static void test_first_attribute_naming_the_operand_is_blamed(void)
{
    strict_on_recording();
    lv_xml_parser_state_t state;
    lv_xml_parser_state_init(&state);
    state.scope.name = "strict_direct_scope";
    const char * attrs[] = {"first", "strict_z + 1", "second", "strict_z - 1", NULL};
    lv_xml_strict_set_element(&state, "probe", attrs);

    lv_xml_parser_state_t * prev = lv_xml_strict_enter(&state);
    bool reported = lv_xml_strict_report(LV_XML_UNRESOLVED_SUBJECT, "strict_z");
    lv_xml_strict_leave(prev);

    TEST_ASSERT_TRUE(reported);
    TEST_ASSERT_EQUAL_UINT32(1, seen_count);
    TEST_ASSERT_EQUAL_STRING("first", seen[0].attribute);
    TEST_ASSERT_EQUAL_STRING("strict_z + 1", seen[0].value);
}

/** Without a callback the report is one ERROR line naming all four parts. */
static void test_report_without_callback_is_an_error_line(void)
{
    ASSERT_XML_REGISTERS("strict_label", LABEL_XML);
    lv_xml_set_strict(true);
    lv_xml_reset_unresolved_count();
    log_capture_start();

    XML_CREATE(helix_test_env_screen(), "strict_label", NULL);

    TEST_ASSERT_EQUAL_UINT32(1, lv_xml_get_unresolved_count());
    TEST_ASSERT_TRUE(log_contains("[Error]"));
    TEST_ASSERT_TRUE(log_contains(
        "Unresolved subject `strict_status`: <lv_label bind_text=\"strict_status\"> in `strict_label` is not bound"));
}

/** A lookup no XML attribute made is not a binding: plain warning, no count. */
static void test_lookup_outside_xml_is_not_counted(void)
{
    strict_on_recording();
    log_capture_start();

    TEST_ASSERT_NULL(lv_xml_get_subject(NULL, "strict_probe"));
    TEST_ASSERT_NULL(lv_xml_get_event_cb(NULL, "strict_probe_cb"));

    TEST_ASSERT_EQUAL_UINT32(0, lv_xml_get_unresolved_count());
    TEST_ASSERT_EQUAL_UINT32(0, seen_count);
    TEST_ASSERT_TRUE(log_contains("No subject was found with name \"strict_probe\"."));
    TEST_ASSERT_TRUE(log_contains("No event was found with name \"strict_probe_cb\""));
}

/** Switch off: the same unresolved XML logs today's warnings, counts nothing
 *  and never calls the callback. */
static void test_switch_off_keeps_todays_behavior(void)
{
    ASSERT_XML_REGISTERS("strict_label", LABEL_XML);
    ASSERT_XML_REGISTERS("strict_button", BUTTON_XML);
    lv_xml_set_unresolved_cb(record_cb, &seen_count);
    lv_xml_set_strict(false);
    lv_xml_reset_unresolved_count();
    log_capture_start();

    lv_obj_t * screen = helix_test_env_screen();
    lv_obj_t * label_root = XML_CREATE(screen, "strict_label", NULL);
    XML_CREATE(screen, "strict_button", NULL);

    TEST_ASSERT_EQUAL_UINT32(0, lv_xml_get_unresolved_count());
    TEST_ASSERT_EQUAL_UINT32(0, seen_count);
    TEST_ASSERT_FALSE(log_contains("Unresolved"));
    TEST_ASSERT_FALSE(log_contains("[Error]"));
    TEST_ASSERT_TRUE(log_contains("No subject was found with name \"strict_status\"."));
    TEST_ASSERT_TRUE(log_contains("Subject \"strict_status\" doesn't exist in label bind_text"));
    TEST_ASSERT_TRUE(log_contains("No event was found with name \"strict_on_go\""));
    TEST_ASSERT_TRUE(log_contains("Couldn't add call function event because `strict_on_go` callback is not found."));
    /* The label is built either way, unbound. */
    ASSERT_NAMED(label_root, "status");
}

/** The default is the compile-time value. */
static void test_default_is_the_compile_time_value(void)
{
    TEST_ASSERT_EQUAL(LV_XML_STRICT_BINDINGS_DEFAULT ? true : false, lv_xml_get_strict());
}

int main(void)
{
    UNITY_BEGIN();

    RUN_TEST(test_default_is_the_compile_time_value);
    RUN_TEST(test_unresolved_subject_is_reported_with_its_origin);
    RUN_TEST(test_unresolved_callback_is_reported_with_its_origin);
    RUN_TEST(test_resolved_references_report_nothing);
    RUN_TEST(test_name_passed_through_a_prop_is_reported);
    RUN_TEST(test_expression_operands_are_reported_one_by_one);
    RUN_TEST(test_nested_instance_reports_against_each_scope);
    RUN_TEST(test_subject_expr_operand_is_reported_at_registration);
    RUN_TEST(test_repeat_count_subject_is_reported);
    RUN_TEST(test_if_cond_operand_is_reported);
    RUN_TEST(test_direct_widget_create_is_reported);
    RUN_TEST(test_instance_site_attribute_is_reported);
    RUN_TEST(test_failed_nested_parse_restores_the_host);
    RUN_TEST(test_declining_callback_falls_back_to_the_error_line);
    RUN_TEST(test_first_attribute_naming_the_operand_is_blamed);
    RUN_TEST(test_report_without_callback_is_an_error_line);
    RUN_TEST(test_lookup_outside_xml_is_not_counted);
    RUN_TEST(test_switch_off_keeps_todays_behavior);

    return UNITY_END();
}
