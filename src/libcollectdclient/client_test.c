/*
 * Copyright (C) 2026 Takuro Ashie <ashie@clear-code.com>
 * SPDX-License-Identifier: MIT
 */

#include "client.c"
#include "testing.h"

DEF_TEST(ping) {
  struct {
    const char *reply;
    const char *error;
  } cases[] = {
      {.reply = "0 PONG\n"},
      {.reply = "-1 Unknown command\n",
       .error = "Server error: Unknown command"},
      {.reply = "0 OK\n", .error = "Unexpected response to PING: OK"},
      {.reply = "1 PONG\nextra\n",
       .error = "Unexpected response to PING: PONG"},
      {.reply = "2 PONG\nextra\n", .error = "Server closed the connection"},
      {.reply = "invalid\n", .error = "Invalid response status"},
      {.reply = "", .error = "Server closed the connection"},
      {.reply = NULL},
  };

  for (size_t i = 0; cases[i].reply != NULL; i++) {
    int sockets[2];
    CHECK_ZERO(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets));
    lcc_connection_t client = {.fh = fdopen(sockets[0], "r+")};
    CHECK_NOT_NULL(client.fh);
    FILE *server = fdopen(sockets[1], "r+");
    CHECK_NOT_NULL(server);

    /* Queue the response before calling the synchronous client. */
    OK(fputs(cases[i].reply, server) != EOF);
    CHECK_ZERO(fflush(server));
    CHECK_ZERO(shutdown(sockets[1], SHUT_WR));
    int status = lcc_ping(&client);
    fclose(client.fh);

    char request[32];
    CHECK_NOT_NULL(fgets(request, sizeof(request), server));
    fclose(server);
    EXPECT_EQ_STR("PING\r\n", request);
    EXPECT_EQ_INT((cases[i].error == NULL ? 0 : -1), status);
    if (cases[i].error != NULL)
      EXPECT_EQ_STR(cases[i].error, lcc_strerror(&client));
  }
  return 0;
}

int main(void) {
  RUN_TEST(ping);
  END_TEST;
}
