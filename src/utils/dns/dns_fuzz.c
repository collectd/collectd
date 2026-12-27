/**
 * Copyright 2026 Florian Forster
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
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

/* libFuzzer harness for handle_packet(), the DNS packet parser used by the
 * dns plugin.
 *
 * The first input byte selects the data link type, the remaining bytes are
 * passed to handle_packet() as a link layer frame. A callback registered with
 * dnstop_set_callback() consumes the parsed rfc1035_header_t and checks its
 * invariants, so that the fuzzer detects bad parses, not only crashes.
 *
 * Build with (see configure.ac):
 *   ./configure CC=clang \
 *     CFLAGS="-g -O1 -fsanitize=fuzzer-no-link,address,undefined" \
 *     LIB_FUZZING_ENGINE="-fsanitize=fuzzer,address,undefined"
 *   make fuzz_utils_dns
 *
 * Run with:
 *   ./fuzz_utils_dns -close_fd_mask=1 corpus/
 *
 * -close_fd_mask=1 silences the plugin mock's log messages on stdout. */

#include "collectd.h"

#include "utils/common/common.h"
#include "utils/dns/dns.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The data link types that handle_packet() supports in this build, guarded by
 * the same preprocessor conditions as the cases in its switch statement. */
static int const datalinks[] = {
    DLT_EN10MB,    DLT_NULL,
#ifdef DLT_RAW
    DLT_RAW,
#endif
#ifdef DLT_LOOP
    DLT_LOOP,
#endif
#ifdef DLT_LINUX_SLL
    DLT_LINUX_SLL,
#endif
#if HAVE_NET_IF_PPP_H
    DLT_PPP,
#endif
};

/* Length of the frame most recently passed to handle_packet(). */
static size_t packet_len;

static void check_string(char const *s) {
  /* Read the whole string so that the address sanitizer can check it. */
  volatile size_t len = strlen(s);
  (void)len;
}

/* fuzz_callback checks the invariants of successfully parsed DNS headers, so
 * that the fuzzer detects bad parses, not only crashes. */
static void fuzz_callback(const rfc1035_header_t *dns) {
  /* The query name is NUL terminated within its buffer. */
  if (strnlen(dns->qname, sizeof(dns->qname)) >= sizeof(dns->qname))
    abort();

  /* handle_dns() replaces line breaks in the query name with spaces. */
  if ((strchr(dns->qname, '\n') != NULL) || (strchr(dns->qname, '\r') != NULL))
    abort();

  /* handle_dns() is called with the length of the DNS message, which is part
   * of the frame passed to handle_packet(). */
  if (dns->length > (uint16_t)packet_len)
    abort();

  /* Read every field, so that the address sanitizer checks them. */
  volatile uint64_t sink = (uint64_t)dns->id;
  sink += dns->qdcount + dns->ancount + dns->nscount + dns->arcount;
  sink += dns->qtype + dns->qclass + dns->length;
  sink += dns->qr + dns->opcode + dns->aa + dns->tc + dns->rd + dns->ra +
          dns->z + dns->ad + dns->cd + dns->rcode;

  /* Consume the header like the dns plugin's dns_child_callback() does. */
  check_string(qtype_str(dns->qtype));
  check_string(opcode_str(dns->opcode));
  check_string(rcode_str(dns->rcode));
  (void)sink;
}

int LLVMFuzzerInitialize(__attribute__((unused)) int *argc,
                         __attribute__((unused)) char ***argv) {
  dnstop_set_callback(fuzz_callback);
  return 0;
}

int LLVMFuzzerTestOneInput(uint8_t const *data, size_t size) {
  if (size < 2)
    return 0;

  int datalink = datalinks[data[0] % STATIC_ARRAY_SIZE(datalinks)];

  /* Copy the frame into an exactly sized allocation, so that the address
   * sanitizer catches reads past the end of the frame. */
  size_t buffer_size = size - 1;
  u_char *pkt = malloc(buffer_size);
  if (pkt == NULL)
    return 0;
  memcpy(pkt, data + 1, buffer_size);

  packet_len = buffer_size;
  struct pcap_pkthdr hdr = {
      .ts =
          {
              .tv_sec = 1700000000,
              .tv_usec = 0,
          },
      .caplen = (bpf_u_int32)buffer_size,
      .len = (bpf_u_int32)buffer_size,
  };

  handle_packet(datalink, NULL, &hdr, pkt);

  free(pkt);
  return 0;
}
