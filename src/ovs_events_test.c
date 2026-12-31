/**
 * collectd - src/ovs_events_test.c
 * Copyright (C) 2026       Bernd Zeimetz
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 **/

#include "collectd.h"

#include "plugin.h"

/* Record everything that is sent by the plugin. */
static char test_output[4096];

static int test_dispatch_values(value_list_t const *vl);
static int test_dispatch_notification(notification_t const *n);
static int test_meta_add_string(notification_t *n, char const *name,
                                char const *value);

#define plugin_dispatch_values test_dispatch_values
#define plugin_dispatch_notification test_dispatch_notification
#define plugin_notification_meta_add_string test_meta_add_string

#include <semaphore.h>

/* Called when the plugin waits for the reply to a request. */
static int test_wait(sem_t *sem);
#define sem_timedwait(sem, timeout) ((void)(timeout), test_wait(sem))

#include "ovs_events.c"    /* sic */
#include "utils/ovs/ovs.c" /* sic */

#include "testing.h"

/* These tests send messages to the plugin over a socket pair instead of a
 * connection to an OVS DB server. */

static void test_print(char const *format, ...) {
  size_t len = strlen(test_output);
  va_list ap;
  va_start(ap, format);
  vsnprintf(test_output + len, sizeof(test_output) - len, format, ap);
  va_end(ap);
}

static int test_dispatch_values(value_list_t const *vl) {
  test_print("%s/%s/%s-%s=" GAUGE_FORMAT, vl->plugin, vl->plugin_instance,
             vl->type, vl->type_instance, vl->values[0].gauge);

  char const *keys[] = {"uuid", "vm-uuid", "iface-id"};
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(keys); i++) {
    char *value = NULL;
    if (meta_data_get_string(vl->meta, keys[i], &value) == 0)
      test_print(" %s=%s", keys[i], value);
    sfree(value);
  }
  test_print("\n");
  return 0;
}

static int test_dispatch_notification(notification_t const *n) {
  test_print("%s/%s/%s-%s severity=%d %s\n", n->plugin, n->plugin_instance,
             n->type, n->type_instance, n->severity, n->message);
  return 0;
}

static int test_meta_add_string(__attribute__((unused)) notification_t *n,
                                char const *name, char const *value) {
  test_print("%s=%s ", name, value);
  return 0;
}

static ovs_db_t test_db;
static int test_server;

/* Connect to the "server", which has subscribed the plugin to the interface
 * table with the ID "1". */
static int test_connect(void) {
  int fds[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0)
    return -1;

  test_db = (ovs_db_t){.sock = fds[0]};
  pthread_mutex_init(&test_db.mutex, NULL);
  pthread_mutex_init(&test_db.sock_mutex, NULL);
  test_server = fds[1];

  test_output[0] = '\0';
  ovs_uid = 0;
  ovs_events_ctx.ovs_db = &test_db;
  ovs_events_ctx.ovs_db_select_params = ovs_events_get_select_params();
  ovs_events_conn_initialize(&test_db);
  return 0;
}

static void test_disconnect(void) {
  ovs_events_config_free();
  ovs_db_callback_remove_all(&test_db);
  ovs_db_sock_close(&test_db);
  close(test_server);
  pthread_mutex_destroy(&test_db.sock_mutex);
  pthread_mutex_destroy(&test_db.mutex);
}

static void test_message(char const *format, char const *arg) {
  char *message = ssnprintf_alloc(format, arg);
  assert(message != NULL);
  ovs_db_json_data_process(&test_db, message, strlen(message));
  free(message);
}

/* "result" and "error" of the reply to the next request */
static char const *test_reply;

static int test_wait(sem_t *sem) {
  char *format = ssnprintf_alloc("{\"id\":\"%" PRIX64 "\",%%s}", ovs_uid);
  assert(format != NULL);
  test_message(format, test_reply);
  free(format);

  /* fails if the reply has not been accepted */
  return sem_trywait(sem);
}

#define UUID "\"_uuid\":[\"uuid\",\"u1\"]"
#define NO_IDS "\"external_ids\":[\"map\",[]]"

DEF_TEST(table_update) {
  struct {
    char const *title;
    char const *updates;
    char const *want;
  } cases[] = {
      {
          .title = "all fields",
          .updates =
              "{\"Interface\":{\"9adf1db2\":{\"new\":{\"name\":\"br0\","
              "\"link_state\":\"up\"," UUID ",\"external_ids\":[\"map\",[["
              "\"attached-mac\",\"fa:16\"],[\"iface-id\",\"i1\"],[\"vm-uuid\","
              "\"v1\"]]]},\"old\":{\"link_state\":\"down\"}}}}",
          .want = "uuid=u1 vm-uuid=v1 iface-id=i1 ovs_events/br0/"
                  "gauge-link_status severity=4 link state of \"br0\" "
                  "interface has been changed to \"UP\"\n",
      },
      {
          .title = "several interfaces",
          .updates = "{\"Interface\":{"
                     "\"a\":{\"new\":{\"name\":\"br0\",\"link_state\":\"down\""
                     "," UUID "," NO_IDS "}},"
                     "\"b\":{\"new\":{\"name\":\"br1\",\"link_state\":\"up\""
                     "," UUID "," NO_IDS "}}}}",
          .want = "uuid=u1 ovs_events/br0/gauge-link_status severity=2 link "
                  "state of \"br0\" interface has been changed to \"DOWN\"\n"
                  "uuid=u1 ovs_events/br1/gauge-link_status severity=4 link "
                  "state of \"br1\" interface has been changed to \"UP\"\n",
      },
      {
          .title = "escape sequences",
          .updates =
              "{\"Interface\":{\"a\":{\"new\":{\"name\":\"\\u00e4\\/"
              "\\\"\",\"link_state\":\"\\u0075p\"," UUID "," NO_IDS "}}}}",
          .want = "uuid=u1 ovs_events/\xc3\xa4/\"/gauge-link_status "
                  "severity=4 link state of \"\xc3\xa4/\"\" interface has "
                  "been changed to \"UP\"\n",
      },
      {
          .title = "state is missing, null, or unknown",
          .updates = "{\"Interface\":{"
                     "\"a\":{\"new\":{\"name\":\"a\"," UUID "," NO_IDS "}},"
                     "\"b\":{\"new\":{\"name\":\"b\",\"link_state\":null," UUID
                     "," NO_IDS "}},"
                     "\"c\":{\"new\":{\"name\":\"c\",\"link_state\":\"x\"," UUID
                     "," NO_IDS "}},"
                     "\"d\":{\"new\":{\"name\":\"d\",\"link_state\":[\"set\","
                     "[]]," UUID "," NO_IDS "}}}}",
          .want = "uuid=u1 ovs_events/a/gauge-link_status severity=2 link "
                  "state of \"a\" interface has been changed to \"DOWN\"\n"
                  "uuid=u1 ovs_events/b/gauge-link_status severity=2 link "
                  "state of \"b\" interface has been changed to \"DOWN\"\n"
                  "uuid=u1 ovs_events/c/gauge-link_status severity=2 link "
                  "state of \"c\" interface has been changed to \"DOWN\"\n"
                  "uuid=u1 ovs_events/d/gauge-link_status severity=2 link "
                  "state of \"d\" interface has been changed to \"DOWN\"\n",
      },
      {
          .title = "IDs with unexpected types are ignored",
          .updates = "{\"Interface\":{\"a\":{\"new\":{\"name\":\"a\"," UUID
                     ",\"external_ids\":[\"map\",[[\"iface-id\",1],"
                     "[\"vm-uuid\",null]]]}},"
                     "\"b\":{\"new\":{\"name\":\"b\"," UUID
                     ",\"external_ids\":[\"set\",[[\"iface-id\",\"i\"]]]}},"
                     "\"c\":{\"new\":{\"name\":\"c\"," UUID
                     ",\"external_ids\":[\"map\",[[\"x\"],[\"iface-id\","
                     "\"i\"]]]}},"
                     "\"d\":{\"new\":{\"name\":\"d\"," UUID
                     ",\"external_ids\":null}}}}",
          .want = "uuid=u1 ovs_events/a/gauge-link_status severity=2 link "
                  "state of \"a\" interface has been changed to \"DOWN\"\n"
                  "uuid=u1 ovs_events/b/gauge-link_status severity=2 link "
                  "state of \"b\" interface has been changed to \"DOWN\"\n"
                  "uuid=u1 ovs_events/c/gauge-link_status severity=2 link "
                  "state of \"c\" interface has been changed to \"DOWN\"\n"
                  "uuid=u1 ovs_events/d/gauge-link_status severity=2 link "
                  "state of \"d\" interface has been changed to \"DOWN\"\n",
      },
      {"no tables", "{}", ""},
      {"no rows", "{\"Interface\":{}}", ""},
      {"table is not an object", "{\"Interface\":[]}", ""},
      {"tables are not an object", "[]", ""},
      {"deleted row", "{\"Interface\":{\"a\":{\"old\":{}}}}", ""},
      {"row is null", "{\"Interface\":{\"a\":null}}", ""},
      {"new row is null", "{\"Interface\":{\"a\":{\"new\":null}}}", ""},
      {"no external IDs",
       "{\"Interface\":{\"a\":{\"new\":{\"name\":\"a\"," UUID "}}}}", ""},
      {"no name", "{\"Interface\":{\"a\":{\"new\":{" UUID "," NO_IDS "}}}}",
       ""},
      {"name is a number",
       "{\"Interface\":{\"a\":{\"new\":{\"name\":1," UUID "," NO_IDS "}}}}",
       ""},
      {"no UUID",
       "{\"Interface\":{\"a\":{\"new\":{\"name\":\"a\"," NO_IDS "}}}}", ""},
      {"incomplete UUID",
       "{\"Interface\":{\"a\":{\"new\":{\"name\":\"a\",\"_uuid\":[\"uuid\"]"
       "," NO_IDS "}}}}",
       ""},
      {"UUID is a number",
       "{\"Interface\":{\"a\":{\"new\":{\"name\":\"a\",\"_uuid\":[\"uuid\",1]"
       "," NO_IDS "}}}}",
       ""},
      {"invalid JSON", "{\"Interface\":", ""},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].title);
    CHECK_ZERO(test_connect());

    test_message("{\"id\":null,\"method\":\"update\",\"params\":[\"1\",%s]}",
                 cases[i].updates);
    EXPECT_EQ_STR(cases[i].want, test_output);

    test_disconnect();
  }

  return 0;
}

/* Messages that do not match the subscription are ignored. */
DEF_TEST(table_update_envelope) {
  char const *messages[] = {
      "{\"id\":1,\"method\":\"update\",\"params\":[\"1\",%s]}",
      "{\"method\":\"update\",\"params\":[\"1\",%s]}",
      "{\"id\":null,\"method\":\"update\",\"params\":[\"9\",%s]}",
      "{\"id\":null,\"method\":\"update\",\"params\":[\"x\",%s]}",
      "{\"id\":null,\"method\":\"update\",\"params\":[1,%s]}",
      "{\"id\":null,\"method\":\"update\",\"params\":[%s]}",
      "{\"id\":null,\"method\":\"update\",\"params\":[\"1\",%s,1]}",
      "{\"id\":null,\"method\":\"update\",\"params\":{\"1\":%s}}",
      "{\"id\":null,\"method\":\"other\",\"params\":[\"1\",%s]}",
      "{\"id\":null,\"method\":null,\"params\":[\"1\",%s]}",
      "[%s]",
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(messages); i++) {
    printf("## Case %zu: %s\n", i, messages[i]);
    CHECK_ZERO(test_connect());

    test_message(messages[i], "{\"Interface\":{\"a\":{\"new\":{\"name\":\"a\","
                              "\"link_state\":\"up\"," UUID "," NO_IDS "}}}}");
    EXPECT_EQ_STR("", test_output);

    test_disconnect();
  }

  return 0;
}

/* Only the configured interfaces are reported. */
DEF_TEST(table_update_configured) {
  oconfig_value_t name = {
      .type = OCONFIG_TYPE_STRING,
      .value.string = "b",
  };
  oconfig_item_t ci = {
      .key = "Interfaces",
      .values = &name,
      .values_num = 1,
  };
  CHECK_ZERO(ovs_events_config_get_interfaces(&ci));
  CHECK_ZERO(test_connect());

  test_message("{\"id\":null,\"method\":\"update\",\"params\":[\"1\","
               "{\"Interface\":{%s}}]}",
               "\"a\":{\"new\":{\"name\":\"a\"," UUID "," NO_IDS "}},"
               "\"b\":{\"new\":{\"name\":\"b\"," UUID "," NO_IDS "}}");
  EXPECT_EQ_STR("uuid=u1 ovs_events/b/gauge-link_status severity=2 link state "
                "of \"b\" interface has been changed to \"DOWN\"\n",
                test_output);

  test_disconnect();
  return 0;
}

DEF_TEST(poll_result) {
  struct {
    char const *title;
    char const *reply; /* result and error */
    char const *want;
    int want_status;
  } cases[] = {
      {
          .title = "all fields",
          .reply = "\"result\":[{\"rows\":[{\"name\":\"br0\",\"link_state\":"
                   "\"up\"," UUID ",\"external_ids\":[\"map\",[[\"iface-id\","
                   "\"i1\"],[\"vm-uuid\",\"v1\"]]]},{\"name\":\"br1\","
                   "\"link_state\":\"down\"," UUID "," NO_IDS "}]},"
                   "{\"rows\":[{\"name\":\"br2\"," UUID "," NO_IDS "}]}],"
                   "\"error\":null",
          .want = "ovs_events/br0/gauge-link_status=1 uuid=u1 vm-uuid=v1 "
                  "iface-id=i1\n"
                  "ovs_events/br1/gauge-link_status=0 uuid=u1\n"
                  "ovs_events/br2/gauge-link_status=0 uuid=u1\n",
      },
      {
          .title = "rows before an invalid one are reported",
          .reply = "\"result\":[{\"rows\":[{\"name\":\"a\"," UUID "," NO_IDS
                   "},{\"name\":\"b\"},{\"name\":\"c\"," UUID "," NO_IDS
                   "}]}],\"error\":null",
          .want = "ovs_events/a/gauge-link_status=0 uuid=u1\n",
      },
      {"no results", "\"result\":[],\"error\":null", ""},
      {"no rows", "\"result\":[{\"rows\":[]}],\"error\":null", ""},
      {"rows are not an array", "\"result\":[{\"rows\":{}}],\"error\":null",
       ""},
      {"rows are missing", "\"result\":[{},null],\"error\":null", ""},
      {"result is null", "\"result\":null,\"error\":null", ""},
      {"result is an object", "\"result\":{},\"error\":null", ""},
      {"error",
       "\"result\":[{\"rows\":[{\"name\":\"a\"," UUID "," NO_IDS "}]}],"
       "\"error\":\"failed\"",
       ""},
      {"error is missing",
       "\"result\":[{\"rows\":[{\"name\":\"a\"," UUID "," NO_IDS "}]}]", "",
       -1},
      {"invalid JSON", "\"result\":[", "", -1},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s\n", i, cases[i].title);
    CHECK_ZERO(test_connect());

    test_reply = cases[i].reply;
    EXPECT_EQ_INT(cases[i].want_status, ovs_events_plugin_read(NULL));
    EXPECT_EQ_STR(cases[i].want, test_output);

    test_disconnect();
  }

  return 0;
}

int main(void) {
  RUN_TEST(table_update);
  RUN_TEST(table_update_envelope);
  RUN_TEST(table_update_configured);
  RUN_TEST(poll_result);

  END_TEST;
}
