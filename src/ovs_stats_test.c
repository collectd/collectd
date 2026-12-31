/**
 * collectd - src/ovs_stats_test.c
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

/* Record the values sent by the plugin. */
static char test_output[8192];

static int test_dispatch_values(value_list_t const *vl);

#define plugin_dispatch_values test_dispatch_values

#include <semaphore.h>

/* Called when the plugin waits for the reply to a request. */
static int test_wait(sem_t *sem);
#define sem_timedwait(sem, timeout) ((void)(timeout), test_wait(sem))

#include "ovs_stats.c"     /* sic */
#include "utils/ovs/ovs.c" /* sic */

#include "testing.h"

/* These tests pass messages to the plugin as if they had been received from an
 * OVS DB server. */

static void test_print(char const *format, ...) {
  size_t len = strlen(test_output);
  va_list ap;
  va_start(ap, format);
  vsnprintf(test_output + len, sizeof(test_output) - len, format, ap);
  va_end(ap);
}

static int test_dispatch_values(value_list_t const *vl) {
  test_print("%s/%s", vl->plugin_instance, vl->type);
  if (vl->type_instance[0] != '\0')
    test_print("-%s", vl->type_instance);
  for (size_t i = 0; i < vl->values_len; i++)
    test_print("%c%" PRIi64, (i == 0) ? '=' : ':', vl->values[i].derive);

  char const *keys[] = {"uuid",  "vm-uuid",  "iface-id", "uuid0",
                        "uuid1", "vm-uuid0", "iface-id0"};
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(keys); i++) {
    char *value = NULL;
    if (meta_data_get_string(vl->meta, keys[i], &value) == 0)
      test_print(" %s=%s", keys[i], value);
    sfree(value);
  }
  test_print("\n");
  return 0;
}

static ovs_db_t test_db;
static int test_server;

/* Initial rows of the tables "Bridge", "Port", and "Interface". */
static char const *test_initial[3];

/* Reply to the subscription of a table with its initial rows. */
static int test_wait(sem_t *sem) {
  char const *tables[] = {"Bridge", "Port", "Interface"};
  /* Four IDs are used per table, the second one is the one of this request. */
  uint64_t index = ovs_uid / 4;
  assert(index < STATIC_ARRAY_SIZE(tables));

  char *message = ssnprintf_alloc("{\"id\":\"%" PRIX64
                                  "\",\"error\":null,\"result\":{\"%s\":%s}}",
                                  ovs_uid, tables[index], test_initial[index]);
  assert(message != NULL);
  ovs_db_json_data_process(&test_db, message, strlen(message));
  free(message);

  /* fails if the reply has not been accepted */
  return sem_trywait(sem);
}

/* Connect to the "server", which has the given initial rows. */
static int test_connect(char const *bridge, char const *port,
                        char const *iface) {
  int fds[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0)
    return -1;

  test_db = (ovs_db_t){.sock = fds[0]};
  pthread_mutex_init(&test_db.mutex, NULL);
  pthread_mutex_init(&test_db.sock_mutex, NULL);
  pthread_mutex_init(&g_stats_lock, NULL);
  test_server = fds[1];

  test_initial[0] = bridge;
  test_initial[1] = port;
  test_initial[2] = iface;
  ovs_uid = 0;
  ovs_stats_initialize(&test_db);
  return 0;
}

static void test_disconnect(void) {
  ovs_stats_conn_terminate();
  ovs_db_callback_remove_all(&test_db);
  ovs_db_sock_close(&test_db);
  close(test_server);
  pthread_mutex_destroy(&g_stats_lock);
  pthread_mutex_destroy(&test_db.sock_mutex);
  pthread_mutex_destroy(&test_db.mutex);
}

static void test_message(char const *id, char const *table, char const *rows) {
  char *message = ssnprintf_alloc(
      "{\"id\":null,\"method\":\"update\",\"params\":[\"%s\",{\"%s\":%s}]}", id,
      table, rows);
  assert(message != NULL);
  ovs_db_json_data_process(&test_db, message, strlen(message));
  free(message);
}

/* Send new or modified rows. See the "subscribe" test for the IDs. */
static void test_update(char const *table, char const *rows) {
  char const *id = (table[0] == 'B') ? "1" : (table[0] == 'P') ? "5" : "9";
  test_message(id, table, rows);
}

/* Send deleted rows. */
static void test_delete(char const *table, char const *rows) {
  char const *id = (table[0] == 'B') ? "3" : (table[0] == 'P') ? "7" : "B";
  test_message(id, table, rows);
}

/* Read the values of the plugin. */
static char const *test_read(void) {
  test_output[0] = '\0';
  ovs_stats_plugin_read(NULL);
  return test_output;
}

#define BRIDGE                                                                 \
  "{\"b\":{\"new\":{\"name\":\"br0\",\"ports\":[\"uuid\",\"p1\"]}}}"
#define PORT                                                                   \
  "{\"p1\":{\"new\":{\"name\":\"eth0\",\"interfaces\":[\"uuid\",\"i1\"]}}}"
#define IFACE(uuid, fields)                                                    \
  "{\"" uuid "\":{\"new\":{\"name\":\"if-" uuid "\",\"_uuid\":[\"uuid\",\""    \
  "" uuid "\"]" fields "}}}"
#define STATS(stats) ",\"statistics\":[\"map\",[" stats "]]"

DEF_TEST(subscribe) {
  CHECK_ZERO(test_connect("{}", "{}", "{}"));

  char buffer[4096];
  ssize_t len = recv(test_server, buffer, sizeof(buffer) - 1, MSG_DONTWAIT);
  buffer[(len > 0) ? len : 0] = '\0';

#define MONITOR(uid, table, columns, initial, insert, delete, modify, id)      \
  "{\"method\":\"monitor\",\"params\":[\"Open_vSwitch\",\"" uid "\",{\""       \
  "" table "\":[{\"columns\":[" columns "],\"select\":{\"initial\":" initial   \
  ",\"insert\":" insert ",\"delete\":" delete ",\"modify\":" modify            \
                                              "}}]}],\"id\":\"" id "\"}"
#define IFACE_COLUMNS "\"name\",\"statistics\",\"_uuid\",\"external_ids\""
  EXPECT_EQ_STR(MONITOR("1", "Bridge", "\"name\",\"ports\"", "true", "true",
                        "false", "true",
                        "2") MONITOR("3", "Bridge", "\"name\",\"ports\"",
                                     "false", "false", "true", "false", "4")
                    MONITOR("5", "Port", "\"name\",\"interfaces\"", "true",
                            "true", "false", "true", "6")
                        MONITOR("7", "Port", "\"name\",\"interfaces\"", "false",
                                "false", "true", "false", "8")
                            MONITOR("9", "Interface", IFACE_COLUMNS, "true",
                                    "true", "false", "true", "A")
                                MONITOR("B", "Interface", IFACE_COLUMNS,
                                        "false", "false", "true", "false", "C"),
                buffer);

  test_disconnect();
  return 0;
}

/* All counters are read, from initial rows as well as from updates. */
DEF_TEST(counters) {
  for (int i = 0; i < 2; i++) {
    /* The value of each counter is its index plus 100. */
    char stats[4096] = "";
    for (int j = 0; j < IFACE_COUNTER_COUNT; j++) {
      size_t len = strlen(stats);
      snprintf(stats + len, sizeof(stats) - len, "%s[\"%s\",%d]",
               (j == 0) ? "" : ",", iface_counter_table[j], 100 + j);
    }
    char *iface = ssnprintf_alloc(IFACE("i1", STATS("%s")), stats);
    CHECK_NOT_NULL(iface);

    if (i == 0) {
      CHECK_ZERO(test_connect(BRIDGE, PORT, iface));
    } else {
      CHECK_ZERO(test_connect("{}", "{}", "{}"));
      test_update("Bridge", BRIDGE);
      test_update("Port", PORT);
      test_update("Interface", iface);
    }
    free(iface);
    CHECK_NOT_NULL(g_port_list_head);
    CHECK_NOT_NULL(g_port_list_head->iface);

    for (int j = 0; j < IFACE_COUNTER_COUNT; j++)
      EXPECT_EQ_INT(100 + j, g_port_list_head->iface->stats[j]);

    char const *output = test_read();
    OK(strstr(output, "br0.eth0/if_collisions=100 uuid0=i1\n") == output);
    OK(strstr(output, "br0.eth0/if_dropped=103:109 uuid0=i1\n") != NULL);
    OK(strstr(output, "br0.eth0/if_packets-good_packets=145:146 uuid0=i1\n") !=
       NULL);

    test_disconnect();
  }

  return 0;
}

DEF_TEST(counter_values) {
  struct {
    char const *stats;
    char const *want;
  } cases[] = {
      {STATS("[\"collisions\",1],[\"rx_bytes\",2],[\"tx_bytes\",3]"),
       "br0.eth0/if_collisions=1 uuid0=i1\n"
       "br0.eth0/if_rx_octets=2 uuid0=i1\n"
       "br0.eth0/if_tx_octets=3 uuid0=i1\n"},
      {STATS("[\"collisions\",0]"), "br0.eth0/if_collisions=0 uuid0=i1\n"},
      {STATS("[\"collisions\",9223372036854775807]"),
       "br0.eth0/if_collisions=9223372036854775807 uuid0=i1\n"},
      /* only one value of a pair */
      {STATS("[\"rx_packets\",1]"), ""},
      {STATS("[\"rx_packets\",1],[\"tx_packets\",2]"),
       "br0.eth0/if_packets=1:2 uuid0=i1\n"},
      /* invalid values */
      {STATS("[\"collisions\",-5]"), ""},
      {STATS("[\"collisions\",9223372036854775808]"), ""},
      {STATS("[\"collisions\",1],[\"collisions\",-9223372036854775808]"),
       "br0.eth0/if_collisions=1 uuid0=i1\n"},
      {STATS("[\"collisions\",1.5]"), ""},
      {STATS("[\"collisions\",1e3]"), ""},
      {STATS("[\"collisions\",\"1\"]"), ""},
      {STATS("[\"collisions\",null]"), ""},
      {STATS("[\"collisions\",true]"), ""},
      {STATS("[\"collisions\"]"), ""},
      {STATS("[]"), ""},
      {STATS(""), ""},
      /* unknown counters are ignored */
      {STATS("[\"unknown\",1],[1,2],[null,3],[\"collisions\",4]"),
       "br0.eth0/if_collisions=4 uuid0=i1\n"},
      /* counters after an invalid entry are ignored */
      {STATS("[\"collisions\",1],{},[\"rx_bytes\",2]"),
       "br0.eth0/if_collisions=1 uuid0=i1\n"},
      /* the statistics have an unexpected type */
      {"", ""},
      {",\"statistics\":null", ""},
      {",\"statistics\":[\"map\"]", ""},
      {",\"statistics\":[\"map\",{}]", ""},
      {",\"statistics\":[\"map\",[[\"collisions\",1]],0]", ""},
      {",\"statistics\":{\"collisions\":1}", ""},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    CHECK_ZERO(test_connect(BRIDGE, PORT, "{}"));

    char *iface = ssnprintf_alloc(IFACE("i1", "%s"), cases[i].stats);
    CHECK_NOT_NULL(iface);
    test_update("Interface", iface);
    free(iface);

    EXPECT_EQ_STR(cases[i].want, test_read());
    test_disconnect();
  }

  return 0;
}

DEF_TEST(external_ids) {
  struct {
    char const *ids;
    char const *want;
  } cases[] = {
      {"[\"map\",[[\"attached-mac\",\"fa:16\"],[\"iface-id\",\"x1\"],"
       "[\"vm-uuid\",\"v1\"]]]",
       " vm-uuid0=v1 iface-id0=x1"},
      {"[\"map\",[[\"iface-id\",\"\\u00e4\\\"\"]]]", " iface-id0=\xc3\xa4\""},
      {"[\"map\",[[\"iface-id\",1],[\"vm-uuid\",null]]]", ""},
      {"[\"map\",[[\"iface-id\"],[1,\"x\"],[\"vm-uuid\",\"v1\"]]]",
       " vm-uuid0=v1"},
      {"[\"map\",[1,[\"vm-uuid\",\"v1\"]]]", ""},
      {"[\"map\",[]]", ""},
      {"[\"map\"]", ""},
      {"null", ""},
      {"{}", ""},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    CHECK_ZERO(test_connect(BRIDGE, PORT, "{}"));

    char *iface = ssnprintf_alloc(
        IFACE("i1", STATS("[\"collisions\",1]") ",\"external_ids\":%s"),
        cases[i].ids);
    CHECK_NOT_NULL(iface);
    test_update("Interface", iface);
    free(iface);

    char want[256];
    ssnprintf(want, sizeof(want), "br0.eth0/if_collisions=1 uuid0=i1%s\n",
              cases[i].want);
    EXPECT_EQ_STR(want, test_read());
    test_disconnect();
  }

  return 0;
}

/* Ports with several interfaces, and statistics of each interface. */
DEF_TEST(interfaces) {
  CHECK_ZERO(test_connect("{}", "{}", "{}"));

  test_update("Bridge",
              "{\"b\":{\"new\":{\"name\":\"br0\",\"ports\":[\"set\",[[\"uuid\","
              "\"p1\"],[\"uuid\",\"p2\"]]]}}}");
  test_update("Port",
              "{\"p1\":{\"new\":{\"name\":\"bond0\",\"interfaces\":[\"set\",[["
              "\"uuid\",\"i1\"],[\"uuid\",\"i2\"]]]}},"
              "\"p2\":{\"new\":{\"name\":\"eth0\",\"interfaces\":[\"uuid\","
              "\"i3\"]}}}");
  test_update(
      "Interface",
      IFACE("i1",
            STATS("[\"collisions\",1]") ",\"external_ids\":["
                                        "\"map\",[[\"vm-uuid\",\"v1\"]]]"));
  test_update("Interface", IFACE("i2", STATS("[\"collisions\",2]")));
  test_update("Interface", IFACE("i3", STATS("[\"collisions\",4]")));

  EXPECT_EQ_STR("br0.eth0/if_collisions=4 uuid0=i3\n"
                "br0.bond0/if_collisions=3 uuid0=i2 uuid1=i1\n",
                test_read());

  interface_stats = true;
  EXPECT_EQ_STR("br0.eth0/if_collisions=4 uuid0=i3\n"
                "br0.eth0.if-i3/if_collisions=4 uuid=i3\n"
                "br0.bond0/if_collisions=3 uuid0=i2 uuid1=i1\n"
                "br0.bond0.if-i2/if_collisions=2 uuid=i2\n"
                "br0.bond0.if-i1/if_collisions=1 uuid=i1 vm-uuid=v1\n",
                test_read());
  interface_stats = false;

  test_delete("Interface", "{\"i2\":{\"old\":{}}}");
  EXPECT_EQ_STR("br0.eth0/if_collisions=4 uuid0=i3\n"
                "br0.bond0/if_collisions=1 uuid0=i1 vm-uuid0=v1\n",
                test_read());

  test_delete("Port", "{\"p2\":{\"old\":{}}}");
  EXPECT_EQ_STR("br0.bond0/if_collisions=1 uuid0=i1 vm-uuid0=v1\n",
                test_read());

  /* rows without the old name are ignored */
  test_delete("Bridge", "{\"b\":{\"old\":{\"name\":1}}}");
  test_delete("Bridge", "{\"b\":{\"old\":null}}");
  test_delete("Bridge", "{\"b\":null}");
  test_delete("Bridge", "{\"b\":{\"old\":{\"name\":\"br1\"}}}");
  EXPECT_EQ_STR("br0.bond0/if_collisions=1 uuid0=i1 vm-uuid0=v1\n",
                test_read());

  test_delete("Bridge", "{\"b\":{\"old\":{\"name\":\"br0\"}}}");
  EXPECT_EQ_STR("", test_read());

  test_disconnect();
  return 0;
}

#define ZEROS "br0.eth0/if_collisions=0\n"

/* Rows with missing or unexpected fields do not break the plugin. Zeros are
 * reported for ports without interfaces. */
DEF_TEST(invalid_rows) {
  struct {
    char const *table;
    char const *rows;
    char const *want; /* first line */
  } cases[] = {
      {"Bridge", "null", ""},
      {"Bridge", "[]", ""},
      {"Bridge", "{\"b\":null}", ""},
      {"Bridge", "{\"b\":{}}", ""},
      {"Bridge", "{\"b\":{\"new\":[]}}", ""},
      {"Bridge", "{\"b\":{\"new\":{}}}", ""},
      {"Bridge", "{\"b\":{\"new\":{\"name\":1}}}", ""},
      {"Bridge", "{\"b\":{\"new\":{\"name\":\"br0\"}}}", ""},
      {"Bridge", "{\"b\":{\"new\":{\"name\":\"br0\",\"ports\":{}}}}", ""},
      {"Bridge", "{\"b\":{\"new\":{\"name\":\"br0\",\"ports\":[]}}}", ""},
      {"Bridge", "{\"b\":{\"new\":{\"name\":\"br0\",\"ports\":[\"set\"]}}}",
       ""},
      {"Bridge", "{\"b\":{\"new\":{\"name\":\"br0\",\"ports\":[\"set\",[]]}}}",
       ""},
      {"Bridge",
       "{\"b\":{\"new\":{\"name\":\"br0\",\"ports\":[\"set\",[1,["
       "\"uuid\",\"p1\"]]]}}}",
       ""},
      {"Bridge", "{\"b\":{\"new\":{\"name\":\"br0\",\"ports\":[\"uuid\"]}}}",
       ""},
      {"Bridge",
       "{\"b\":{\"new\":{\"name\":\"br0\",\"ports\":[\"uuid\",1]}}"
       "}",
       ""},
      {"Port", "null", ""},
      {"Port", "[]", ""},
      {"Port", "{\"p1\":null}", ""},
      {"Port", "{\"p1\":{}}", ""},
      {"Port", "{\"p1\":{\"new\":{}}}", ""},
      {"Port", "{\"p1\":{\"new\":{\"name\":1}}}", ""},
      {"Port", "{\"p1\":{\"new\":{\"name\":\"eth0\"}}}", ZEROS},
      {"Port", "{\"p1\":{\"new\":{\"name\":\"eth0\",\"interfaces\":null}}}",
       ZEROS},
      {"Port", "{\"p1\":{\"new\":{\"name\":\"eth0\",\"interfaces\":[]}}}",
       ZEROS},
      {"Port",
       "{\"p1\":{\"new\":{\"name\":\"eth0\",\"interfaces\":[\"uuid\"]}}}",
       ZEROS},
      {"Port",
       "{\"p1\":{\"new\":{\"name\":\"eth0\",\"interfaces\":[\"set\","
       "{}]}}}",
       ZEROS},
      {"Port",
       "{\"p1\":{\"new\":{\"name\":\"eth0\",\"interfaces\":[\"set\",["
       "[\"uuid\"],1,[\"uuid\",2]]]}}}",
       ZEROS},
      {"Interface", "null", ""},
      {"Interface", "[]", ""},
      {"Interface", "{\"i1\":null}", ""},
      {"Interface", "{\"i1\":{}}", ""},
      {"Interface", "{\"i1\":{\"new\":[]}}", ""},
      {"Interface",
       "{\"i1\":{\"new\":{\"_uuid\":[\"uuid\",\"i1\"]" STATS(
           "[\"collisions\",1]") "}}}",
       ""},
      {"Interface",
       "{\"i1\":{\"new\":{\"name\":\"i\"" STATS("[\"collisions\",1]") "}}}",
       ""},
      {"Interface",
       "{\"i1\":{\"new\":{\"name\":\"i\",\"_uuid\":[\"uuid\"]"
       "" STATS("[\"collisions\",1]") "}}}",
       ""},
      {"Interface",
       "{\"i1\":{\"new\":{\"name\":\"i\",\"_uuid\":[\"uuid\",1]"
       "" STATS("[\"collisions\",1]") "}}}",
       ""},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("## Case %zu: %s %s\n", i, cases[i].table, cases[i].rows);
    char const *table = cases[i].table;
    char const *rows = cases[i].rows;

    CHECK_ZERO(test_connect((table[0] == 'B') ? rows : BRIDGE,
                            (table[0] == 'P') ? rows : PORT,
                            (table[0] == 'I') ? rows : "{}"));
    test_update(table, rows);

    test_read();
    char *newline = strchr(test_output, '\n');
    if (newline != NULL)
      newline[1] = '\0';
    EXPECT_EQ_STR(cases[i].want, test_output);

    test_delete(table, rows);
    test_read();
    test_disconnect();
  }

  return 0;
}

/* Only the configured bridges are reported. */
DEF_TEST(monitored_bridges) {
  bridge_list_t monitored = {.name = "br1"};
  g_monitored_bridge_list_head = &monitored;
  CHECK_ZERO(test_connect("{}", "{}", "{}"));

  test_update("Bridge",
              "{\"a\":{\"new\":{\"name\":\"br0\",\"ports\":[\"uuid\",\"p1\"]}},"
              "\"b\":{\"new\":{\"name\":\"br1\",\"ports\":[\"uuid\",\"p2\"]}}"
              "}");
  test_update("Port",
              "{\"p1\":{\"new\":{\"name\":\"eth0\",\"interfaces\":[\"uuid\","
              "\"i1\"]}},"
              "\"p2\":{\"new\":{\"name\":\"eth1\",\"interfaces\":[\"uuid\","
              "\"i2\"]}}}");
  test_update("Interface", IFACE("i1", STATS("[\"collisions\",1]")));
  test_update("Interface", IFACE("i2", STATS("[\"collisions\",2]")));
  EXPECT_EQ_STR("br1.eth1/if_collisions=2 uuid0=i2\n", test_read());

  test_disconnect();
  g_monitored_bridge_list_head = NULL;
  return 0;
}

int main(void) {
  RUN_TEST(subscribe);
  RUN_TEST(counters);
  RUN_TEST(counter_values);
  RUN_TEST(external_ids);
  RUN_TEST(interfaces);
  RUN_TEST(invalid_rows);
  RUN_TEST(monitored_bridges);

  END_TEST;
}
