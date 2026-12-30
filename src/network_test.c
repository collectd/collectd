/**
 * Copyright (C) 2019       Florian octo Forster
 *
 * ISC License (ISC)
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 **/

#define TEST_PLUGIN_NETWORK 1

#include "network.c" /* (sic) */

#include "plugin_mock.h"
#include "testing.h"

/* Capture the metric families dispatched by parse_packet(), via
 * fake_plugin_dispatch_metric_family(). */
static metric_family_t *dispatched[8];
static size_t dispatched_num;

static int test_dispatch_metric_family(metric_family_t const *fam) {
  if (dispatched_num >= STATIC_ARRAY_SIZE(dispatched))
    return ENOBUFS;

  dispatched[dispatched_num] = metric_family_clone(fam);
  dispatched_num++;
  return 0;
}

static void dispatched_reset(void) {
  for (size_t i = 0; i < dispatched_num; i++)
    metric_family_free(dispatched[i]);
  dispatched_num = 0;
}

char *raw_packet_data[] = {
    "0000000e6c6f63616c686f7374000008000c1513676ac3a6e0970009000c00000002800000"
    "000002000973776170000004000973776170000005000966726565000006000f0001010000"
    "0080ff610f420008000c1513676ac3a8fc120004000c737761705f696f0000050007696e00"
    "0006000f00010200000000000000000008000c1513676ac3a9077d000500086f7574000006"
    "000f00010200000000000000000008000c1513676ac3bd2a8c0002000e696e746572666163"
    "65000003000965746830000004000e69665f6f637465747300000500050000060018000202"
    "02000000000000000000000000000000000008000c1513676ac3bd5a970004000e69665f65"
    "72726f7273000006001800020202000000000000000000000000000000000008000c151367"
    "6ac3bd7fea000300076c6f000004000e69665f6f6374657473000006001800020202000000"
    "000009e79c000000000009e79c0008000c1513676ac3bdaae60003000a776c616e30000006"
    "001800020202000000001009fa5400000000011cf6670008000c1513676ac3bdb0e0000400"
    "0e69665f6572726f7273000006001800020202000000000000000000000000000000000008"
    "000c1513676ac3bd3d6d0003000965746830000004000f69665f7061636b65747300000600"
    "1800020202000000000000000000000000000000000008000c1513676ac3bdae290003000a"
    "776c616e300000060018000202020000000000032f8f00000000000205e50008000c151367"
    "6ac3bdbb7b0003000c646f636b657230000006001800020202000000000000000000000000"
    "000000000008000c1513676ac3bda0db000300076c6f000004000e69665f6572726f727300"
    "0006001800020202000000000000000000000000000000000008000c1513676ac3bdbde800"
    "03000c646f636b657230000006001800020202000000000000000000000000000000000008"
    "000c1513676ac3bd8d8e000300076c6f000004000f69665f7061636b657473000006001800"
    "0202020000000000000c9c0000000000000c9c0008000c1513676ac3bdb90b0003000c646f"
    "636b657230000004000e69665f6f6374657473000006001800020202000000000000000000"
    "000000000000000008000c1513676ac469b10f0002000e70726f6365737365730000030005"
    "000004000d70735f7374617465000005000c7a6f6d62696573000006000f00010100000000"
    "000000000008000c1513676ac469a4a30005000d736c656570696e67000006000f00010100"
    "00000000006e400008000c1513676ac469c6320005000b706167696e67000006000f000101"
    "00000000000000000008000c1513676ac469f06e0005000c626c6f636b6564000006000f00"
    "010100000000000000000008000c1513676ac4698af40005000c72756e6e696e6700000600"
    "0f00010100000000000000000008000c1513676ac469bbe10005000c73746f707065640000"
    "06000f00010100000000000000000008000c1513676ac46b8e710004000e666f726b5f7261"
    "74650000050005000006000f0001020000000000001bcf0008000c1513676d437f12960002"
    "00086370750000030006300000040008637075000005000b73797374656d000006000f0001"
    "0200000000000021870008000c1513676d437f36020005000969646c65000006000f000102"
    "000000000005847a0008000c1513676d437f979b0005000977616974000006000f00010200"
    "000000000005210008000c1513676d43802ff60005000c736f6674697271000006000f0001"
    "02000000000000001f0008000c1513676d43803b3a0005000a737465616c000006000f0001"
    "020000000000000000",
    "0000000e6c6f63616c686f7374000008000c1513676d4380551f0009000c00000002800000"
    "00000200086370750000030006310000040008637075000005000975736572000006000f00"
    "01020000000000007cad0008000c1513676d43805dbe000500096e696365000006000f0001"
    "0200000000000001de0008000c1513676d4380697d0005000b73797374656d000006000f00"
    "01020000000000001ce80008000c1513676d438072bd0005000969646c65000006000f0001"
    "02000000000005931c0008000c1513676d43807c430005000977616974000006000f000102"
    "000000000000094b0008000c1513676d43808cee0005000c736f6674697271000006000f00"
    "010200000000000000120008000c1513676d4380843a0005000e696e746572727570740000"
    "06000f00010200000000000000000008000c1513676d438096230005000a737465616c0000"
    "06000f00010200000000000000000008000c1513676d4380aa9c0003000632000005000975"
    "736572000006000f00010200000000000089580008000c1513676d4380b29f000500096e69"
    "6365000006000f00010200000000000003610008000c1513676d4380c44c0005000969646c"
    "65000006000f000102000000000005873d0008000c1513676d4380bc0f0005000b73797374"
    "656d000006000f000102000000000000201d0008000c1513676d4380cea400050009776169"
    "74000006000f00010200000000000005810008000c1513676d4380d7370005000e696e7465"
    "7272757074000006000f00010200000000000000000008000c1513676d4380ea830005000a"
    "737465616c000006000f00010200000000000000000008000c1513676d437eef6200030006"
    "3000000500096e696365000006000f00010200000000000003920008000c1513676d4380e0"
    "260003000632000005000c736f6674697271000006000f0001020000000000000016000800"
    "0c1513676d438101410003000633000005000975736572000006000f000102000000000000"
    "7d8a0008000c1513676d438109f5000500096e696365000006000f00010200000000000004"
    "350008000c1513676d4380244b0003000630000005000e696e74657272757074000006000f"
    "00010200000000000000000008000c1513676d438122070003000633000005000969646c65"
    "000006000f0001020000000000058eb60008000c1513676d43812e83000500097761697400"
    "0006000f0001020000000000000ca80008000c1513676d438141480005000c736f66746972"
    "71000006000f000102000000000000001e0008000c1513676d43814a5d0005000a73746561"
    "6c000006000f00010200000000000000000008000c1513676d4381149e0005000b73797374"
    "656d000006000f0001020000000000001b9a0008000c1513676d437ea86000030006300000"
    "05000975736572000006000f00010200000000000089a80008000c1513676d438138190003"
    "000633000005000e696e74657272757074000006000f00010200000000000000000008000c"
    "1513676d438a9ca00002000e696e74657266616365000003000965746830000004000e6966"
    "5f6f6374657473000005000500000600180002020200000000000000000000000000000000"
    "0008000c1513676d438aea760004000f69665f7061636b6574730000060018000202020000"
    "00000000000000000000000000000008000c1513676d438b214d0004000e69665f6572726f"
    "727300000600180002020200000000000000000000000000000000",
    "0000000e6c6f63616c686f7374000008000c1513676d438aac590009000c00000002800000"
    "000002000764660000030009726f6f74000004000f64665f636f6d706c6578000005000966"
    "726565000006000f0001010000004c077e57420008000c1513676d438b6ada0005000d7265"
    "736572766564000006000f00010100000000338116420008000c1513676d438b7a17000200"
    "0e696e7465726661636500000300076c6f000004000e69665f6f6374657473000005000500"
    "0006001800020202000000000009ecf5000000000009ecf50008000c1513676d438b757800"
    "02000764660000030009726f6f74000004000f64665f636f6d706c65780000050009757365"
    "64000006000f000101000000e0a41b26420008000c1513676d438b8ed20002000e696e7465"
    "726661636500000300076c6f000004000e69665f6572726f72730000050005000006001800"
    "020202000000000000000000000000000000000008000c1513676d438b86bf0004000f6966"
    "5f7061636b6574730000060018000202020000000000000c9d0000000000000c9d0008000c"
    "1513676d438bb3e60003000a776c616e300000060018000202020000000000032fab000000"
    "00000205ed0008000c1513676d438bd62e0003000c646f636b657230000004000e69665f6f"
    "6374657473000006001800020202000000000000000000000000000000000008000c151367"
    "6d438bbc8f0003000a776c616e30000004000e69665f6572726f7273000006001800020202"
    "000000000000000000000000000000000008000c1513676d438bdf030003000c646f636b65"
    "7230000004000f69665f7061636b6574730000060018000202020000000000000000000000"
    "00000000000008000c1513676d438baaf10003000a776c616e30000004000e69665f6f6374"
    "65747300000600180002020200000000100a042300000000011cfa460008000c1513676d43"
    "8c5f100002000764660000030009626f6f74000004000f64665f636f6d706c657800000500"
    "0966726565000006000f0001010000000010e198410008000c1513676d438c689c0005000d"
    "7265736572766564000006000f00010100000000804c68410008000c1513676d438c70ce00"
    "05000975736564000006000f0001010000000020ea9e410008000c1513676d438be7bc0002"
    "000e696e74657266616365000003000c646f636b657230000004000e69665f6572726f7273"
    "0000050005000006001800020202000000000000000000000000000000000008000c151367"
    "6d43beca8c0002000c656e74726f70790000030005000004000c656e74726f707900000600"
    "0f0001010000000000088f400008000c1513676d43bf1d13000200096c6f61640000040009"
    "6c6f6164000006002100030101019a9999999999a93f666666666666d63f5c8fc2f5285cdf"
    "3f0008000c1513676d43c02b85000200096469736b00000300087364610000040010646973"
    "6b5f6f63746574730000060018000202020000000075887800000000005b6f3c000008000c"
    "1513676d43c06d1f0004000d6469736b5f6f7073000006001800020202000000000003cbbd"
    "000000000001c0510008000c1513676d43c08b6a0004000e6469736b5f74696d6500000600"
    "1800020202000000000000003f00000000000001720008000c1513676d43c0a5fb00040010"
    "6469736b5f6d65726765640000060018000202020000000000001285000000000000f80100"
    "08000c1513676d43c0c8b4000300097364613100000400106469736b5f6f63746574730000"
    "060018000202020000000001107c000000000000003c00",
    "0000000e6c6f63616c686f7374000008000c1513676d43c0d00a0009000c00000002800000"
    "00000200096469736b000003000973646131000004000d6469736b5f6f7073000006001800"
    "020202000000000000029b00000000000000080008000c1513676d43c0d7b20004000e6469"
    "736b5f74696d650000060018000202020000000000000004000000000000000f0008000c15"
    "13676d43c0df73000400106469736b5f6d6572676564000006001800020202000000000000"
    "0fb400000000000000010008000c1513676d43c0f87c000300097364613200000400106469"
    "736b5f6f637465747300000600180002020200000000000008000000000000000000000800"
    "0c1513676d43c1003e0004000d6469736b5f6f707300000600180002020200000000000000"
    "0200000000000000000008000c1513676d43c107bf000400106469736b5f6d657267656400"
    "0006001800020202000000000000000000000000000000000008000c1513676d43c12fa400"
    "03000973646135000004000d6469736b5f6f7073000006001800020202000000000003c867"
    "000000000001aef20008000c1513676d43c13d5e000400106469736b5f6d65726765640000"
    "0600180002020200000000000002d1000000000000f8000008000c1513676d43c136a90004"
    "000e6469736b5f74696d65000006001800020202000000000000003f000000000000011c00"
    "08000c1513676d43c1740500030009646d2d3000000400106469736b5f6f63746574730000"
    "060018000202020000000074596400000000005b6f00000008000c1513676d43c179c70004"
    "000d6469736b5f6f7073000006001800020202000000000003cae4000000000002b0f30008"
    "000c1513676d43c18abe000400106469736b5f6d6572676564000006001800020202000000"
    "000000000000000000000000000008000c1513676d43c181b90004000e6469736b5f74696d"
    "650000060018000202020000000000000040000000000000013e0008000c1513676d43c1a9"
    "5e00030009646d2d3100000400106469736b5f6f6374657473000006001800020202000000"
    "00000e000000000000000000000008000c1513676d43c1b7ea0004000e6469736b5f74696d"
    "65000006001800020202000000000000000200000000000000000008000c1513676d43c1b0"
    "3e0004000d6469736b5f6f707300000600180002020200000000000000e000000000000000"
    "000008000c1513676d43c1c00d000400106469736b5f6d6572676564000006001800020202"
    "000000000000000000000000000000000008000c1513676d43c12818000300097364613500"
    "000400106469736b5f6f637465747300000600180002020200000000746c6400000000005b"
    "6f00000008000c1513676d43d320a80002000c62617474657279000003000630000004000b"
    "636861726765000006000f0001018fc2f5285c2f58400008000c1513676d43d36fd6000400"
    "0c63757272656e74000006000f00010100000000000000800008000c1513676d43d3cdb600"
    "04000c766f6c74616765000006000f000101736891ed7cbf28400008000c1513676d43d59d"
    "d60002000869727100000300050000040008697271000005000630000006000f0001020000"
    "0000000000110008000c1513676d43d5d2cf0005000631000006000f000102000000000000"
    "00100008000c1513676d43d5fe820005000638000006000f00010200000000000000010008"
    "000c1513676d43d635440005000639000006000f00010200000000000035210008000c1513"
    "676d43d66265000500073132000006000f0001020000000000000790",
    "0000000e6c6f63616c686f7374000008000c1513676d43d68e940009000c00000002800000"
    "0000020008697271000004000869727100000500073136000006000f000102000000000000"
    "00210008000c1513676d43d69be20002000a7573657273000004000a757365727300000500"
    "05000006000f00010100000000000010400008000c1513676d43d6aa5d0002000869727100"
    "0004000869727100000500073233000006000f00010200000000000000250008000c151367"
    "6d43d6c7dc000500073431000006000f000102000000000000ff7d0008000c1513676d43d6"
    "e23d000500073432000006000f00010200000000000008070008000c1513676d43d9aa3a00"
    "0500073437000006000f0001020000000000079a260008000c1513676d43d9cca900050007"
    "3438000006000f00010200000000000000c70008000c1513676d43d9ea5d00050007343900"
    "0006000f00010200000000000004c20008000c1513676d43da050e00050007353000000600"
    "0f000102000000000000001c0008000c1513676d43da1efa000500084e4d49000006000f00"
    "010200000000000000000008000c1513676d43da3c82000500084c4f43000006000f000102"
    "000000000018d3080008000c1513676d43da544e00050008535055000006000f0001020000"
    "0000000000000008000c1513676d43da6cca00050008504d49000006000f00010200000000"
    "000000000008000c1513676d43da885400050008495749000006000f000102000000000000"
    "a9da0008000c1513676d43daa23a00050008525452000006000f0001020000000000000003"
    "0008000c1513676d43dabaed00050008524553000006000f00010200000000000ac8360008"
    "000c1513676d43dad4150005000843414c000006000f000102000000000000191f0008000c"
    "1513676d43daeef300050008544c42000006000f000102000000000003dbdc0008000c1513"
    "676d43db11410005000854524d000006000f00010200000000000000000008000c1513676d"
    "43db292c00050008544852000006000f00010200000000000000000008000c1513676d43db"
    "411d000500084d4345000006000f00010200000000000000000008000c1513676d43db5b59"
    "000500084d4350000006000f000102000000000000003c0008000c1513676d43db68010005"
    "0008455252000006000f00010200000000000000000008000c1513676d43db758a00050008"
    "4d4953000006000f00010200000000000000000008000c1513676d43dd2e800002000b6d65"
    "6d6f7279000004000b6d656d6f7279000005000975736564000006000f00010100000000fe"
    "bbe0410008000c1513676d43dd3f4b0005000d6275666665726564000006000f0001010000"
    "000070fbc8410008000c1513676d43dd48700005000b636163686564000006000f00010100"
    "000000c008df410008000c1513676d43dd51c60005000966726565000006000f0001010000"
    "0080481d05420008000c1513676d43dec7e300020009737761700000040009737761700000"
    "05000975736564000006000f00010100000000000000000008000c1513676d43ded4490005"
    "000966726565000006000f00010100000080ff610f420008000c1513676d43dedcfd000500"
    "0b636163686564000006000f00010100000000000000000008000c1513676d43d715e30002"
    "0008697271000004000869727100000500073434000006000f0001020000000000031b6100"
    "08000c1513676d43d73116000500073435000006000f00010200000000000000180008000c"
    "1513676d43ee00150002000973776170000004000c737761705f696f0000050007696e0000"
    "06000f0001020000000000000000",
};

static int decode_string(char const *in, uint8_t *out, size_t *out_size) {
  size_t in_size = strlen(in);
  if (*out_size < (in_size / 2))
    return -1;
  *out_size = in_size / 2;

  for (size_t i = 0; i < *out_size; i++) {
    char tmp[] = {in[2 * i], in[2 * i + 1], 0};
    out[i] = (uint8_t)strtoul(tmp, NULL, 16);
  }

  return 0;
}

DEF_TEST(parse_packet) {
  sockent_t se = {0};

  for (size_t i = 0; i < sizeof(raw_packet_data) / sizeof(raw_packet_data[0]);
       i++) {
    uint8_t buffer[network_config_packet_size];
    size_t buffer_size = sizeof(buffer);

    EXPECT_EQ_INT(0, decode_string(raw_packet_data[i], buffer, &buffer_size));
    EXPECT_EQ_INT(0, parse_packet(&se, buffer, buffer_size, 0, NULL, NULL));
  }
  EXPECT_EQ_INT(139, (int)stats_values_dispatched);

  return 0;
}

DEF_TEST(parse_part_number) {
  struct {
    uint8_t data[12];
    int want_status;
  } cases[] = {
      /* valid TIME part */
      {{0x00, 0x01, 0x00, 0x0c, 0, 0, 0, 0, 0, 0, 0, 0x2a}, 0},
      /* header claims fewer bytes than are consumed */
      {{0x00, 0x01, 0x00, 0x04, 0, 0, 0, 0, 0, 0, 0, 0x2a}, -1},
      /* header claims more bytes than are consumed */
      {{0x00, 0x01, 0x00, 0x0d, 0, 0, 0, 0, 0, 0, 0, 0x2a}, -1},
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    void *buffer = cases[i].data;
    size_t buffer_size = sizeof(cases[i].data);
    uint64_t value = 0;

    EXPECT_EQ_INT(cases[i].want_status,
                  parse_part_number(&buffer, &buffer_size, &value));
    if (cases[i].want_status == 0) {
      EXPECT_EQ_UINT64(42, value);
      EXPECT_EQ_UINT64(0, buffer_size);
    }
  }

  return 0;
}

/* A packet consisting of TIME parts whose header claims a length of 4 bytes
 * used to make parse_packet() read past the end of the receive buffer. Use an
 * exactly sized heap allocation so ASan / valgrind catch regressions. */
DEF_TEST(parse_packet_short_number_part) {
  sockent_t se = {0};
  uint8_t const part[] = {0x00, 0x01, 0x00, 0x04, 0, 0, 0, 0, 0, 0, 0, 0};
  size_t const num_parts = 16;
  size_t const buffer_size = num_parts * sizeof(part);

  uint8_t *buffer = malloc(buffer_size);
  CHECK_NOT_NULL(buffer);
  for (size_t i = 0; i < num_parts; i++)
    memcpy(buffer + i * sizeof(part), part, sizeof(part));

  EXPECT_EQ_INT(-1, parse_packet(&se, buffer, buffer_size, 0, NULL, NULL));

  free(buffer);
  return 0;
}

DEF_TEST(parse_packet_absolute_metric) {
  sockent_t se = {0};

  /* Packet with an ABSOLUTE metric followed by a GAUGE metric */
  char const *gauge_after_absolute =
      "0000000e6c6f63616c686f7374000008000c1513676ac3a6e0970009000c00000002800"
      "0000000020009746573740000040009746573740000050008616273000006000f000103"
      "000000000000002a0005000a6761756765000006000f00010100000080ff610f42";

  /* Packet with an ABSOLUTE metric followed by a DERIVE metric */
  char const *derive_after_absolute =
      "0000000e6c6f63616c686f7374000008000c1513676ac3a6e0970009000c00000002800"
      "0000000020009746573740000040009746573740000050008616273000006000f000103"
      "000000000000002a0005000b646572697665000006000f0001020000000000000054";

  char const *cases[] = {
      gauge_after_absolute,
      derive_after_absolute,
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    uint8_t buffer[network_config_packet_size];
    size_t buffer_size = sizeof(buffer);
    derive_t dispatched_before = stats_values_dispatched;

    EXPECT_EQ_INT(0, decode_string(cases[i], buffer, &buffer_size));
    EXPECT_EQ_INT(0, parse_packet(&se, buffer, buffer_size, 0, NULL, NULL));
    EXPECT_EQ_INT((int)dispatched_before + 1, (int)stats_values_dispatched);
  }

  return 0;
}

/* Test that sockent_client_connect() falls back to the existing socket when
 * DNS re-resolution fails (ResolveInterval path). Without the fix, this would
 * return -1 and leave next_resolve_reconnect stuck at 0, causing all subsequent
 * sends to fail permanently. */
DEF_TEST(reconnect_dns_failure_with_valid_fd) {
  sockent_t *se = sockent_create(SOCKENT_TYPE_CLIENT);
  OK(se != NULL); /* allocation must succeed */

  se->node = strdup("this.hostname.is.guaranteed.to.not.resolve.invalid");

  /* Open a real UDP socket to simulate an already-connected state. */
  int orig_fd = socket(AF_INET, SOCK_DGRAM, 0);
  EXPECT_EQ_INT(1, orig_fd >= 0 ? 1 : 0); /* socket() must succeed */
  se->data.client.fd = orig_fd;

  /* Provide a dummy addr so the existing socket "looks" fully initialized. */
  se->data.client.addr = calloc(1, sizeof(*se->data.client.addr));
  se->data.client.addrlen = sizeof(struct sockaddr_in);

  /* Force a scheduled reconnect: interval = 60s, next reconnect in the past. */
  se->data.client.resolve_interval = TIME_T_TO_CDTIME_T(60);
  se->data.client.next_resolve_reconnect = 0;

  /* With the fix: DNS failure on a reconnect must NOT drop the old socket. */
  int status = sockent_client_connect(se);
  EXPECT_EQ_INT(0, status);                   /* must succeed (use old fd) */
  EXPECT_EQ_INT(orig_fd, se->data.client.fd); /* fd must be unchanged */
  OK(se->data.client.next_resolve_reconnect > 0); /* retry rescheduled */

  close(orig_fd);
  sfree(se->data.client.addr);
  sfree(se->node);
  sfree(se);
  return 0;
}

/* Test that sockent_client_connect() returns -1 when DNS fails and there is
 * no existing socket to fall back to (fd == -1). This is the startup / first-
 * connect failure path and must remain unchanged. */
DEF_TEST(reconnect_dns_failure_no_fd) {
  sockent_t *se = sockent_create(SOCKENT_TYPE_CLIENT);
  OK(se != NULL);

  se->node = strdup("this.hostname.is.guaranteed.to.not.resolve.invalid");
  /* fd stays -1 (set by sockent_create), no resolve_interval needed */

  int status = sockent_client_connect(se);
  EXPECT_EQ_INT(-1, status); /* must fail — nothing to fall back to */
  EXPECT_EQ_INT(-1, se->data.client.fd); /* fd must stay -1 */

  sfree(se->node);
  sfree(se);
  return 0;
}

DEF_TEST(metric_family_roundtrip) {
  cdtime_t time = TIME_T_TO_CDTIME_T(1700000000);
  cdtime_t interval = TIME_T_TO_CDTIME_T(10);

  metric_family_t families[] = {
      {
          .name = "system.filesystem.usage",
          .unit = "By",
          .type = METRIC_TYPE_UP_DOWN,
      },
      /* same resource, type and unit; shares a label name */
      {
          .name = "system.filesystem.limit",
          .unit = "By",
          .type = METRIC_TYPE_UP_DOWN,
      },
      /* different resource, type and unit; shares no label name */
      {
          .name = "system.cpu.utilization",
          .type = METRIC_TYPE_GAUGE,
      },
  };
  metric_family_t *usage = &families[0];
  metric_family_t *limit = &families[1];
  metric_family_t *cpu = &families[2];

  CHECK_ZERO(
      metric_family_resource_attribute_update(usage, "host.name", "example"));
  CHECK_ZERO(
      metric_family_resource_attribute_update(usage, "host.id", "c0ffee"));
  CHECK_ZERO(
      metric_family_resource_attribute_update(limit, "host.name", "example"));
  CHECK_ZERO(
      metric_family_resource_attribute_update(limit, "host.id", "c0ffee"));
  CHECK_ZERO(
      metric_family_resource_attribute_update(cpu, "service.name", "collectd"));

  metric_t templ = {.time = time, .interval = interval};
  CHECK_ZERO(metric_label_set(&templ, "system.device", "/dev/sda1"));
  CHECK_ZERO(metric_family_append(usage, "system.filesystem.state", "used",
                                  (value_t){.up_down = 1234567890123}, &templ));
  CHECK_ZERO(metric_family_append(usage, "system.filesystem.state", "free",
                                  (value_t){.up_down = -1}, &templ));
  CHECK_ZERO(metric_family_append(usage, NULL, NULL, (value_t){.up_down = 42},
                                  &templ));
  CHECK_ZERO(metric_family_append(limit, NULL, NULL, (value_t){.up_down = 23},
                                  &templ));
  metric_reset(&templ);

  CHECK_ZERO(metric_family_append(
      cpu, "cpu.logical_number", "0", (value_t){.gauge = 0.25},
      &(metric_t){.time = time + 1, .interval = interval}));

  char buffer[1452] = {0};
  size_t buffer_fill = 0;
  send_state_t state = {0};

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(families); i++) {
    for (size_t j = 0; j < families[i].metric.num; j++) {
      int status =
          add_to_buffer(buffer + buffer_fill, sizeof(buffer) - buffer_fill,
                        &state, families[i].metric.ptr + j);
      OK(status > 0);
      buffer_fill += (size_t)status;
    }
  }

  /* A metric that does not fit reports ENOBUFS. */
  EXPECT_EQ_INT(-ENOBUFS, add_to_buffer(buffer + buffer_fill, 8, &state,
                                        usage->metric.ptr));
  send_state_reset(&state);

  dispatched_reset();
  sockent_t se = {0};
  EXPECT_EQ_INT(0, parse_packet(&se, buffer, buffer_fill, 0, NULL, NULL));

  EXPECT_EQ_INT(STATIC_ARRAY_SIZE(families), dispatched_num);
  for (size_t i = 0; i < dispatched_num; i++) {
    metric_family_t const *want = &families[i];
    metric_family_t const *got = dispatched[i];

    EXPECT_EQ_STR(want->name, got->name);
    EXPECT_EQ_STR(want->unit, got->unit);
    EXPECT_EQ_INT(want->type, got->type);
    EXPECT_EQ_INT(0, label_set_compare(want->resource, got->resource));
    EXPECT_EQ_INT(want->metric.num, got->metric.num);

    for (size_t j = 0; j < got->metric.num; j++) {
      metric_t const *want_m = want->metric.ptr + j;
      metric_t const *got_m = got->metric.ptr + j;

      EXPECT_EQ_INT(0, label_set_compare(want_m->label, got_m->label));
      EXPECT_EQ_UINT64(want_m->time, got_m->time);
      EXPECT_EQ_UINT64(want_m->interval, got_m->interval);
      if (IS_DOUBLE(want->type))
        EXPECT_EQ_DOUBLE(want_m->value.gauge, got_m->value.gauge);
      else
        EXPECT_EQ_UINT64(want_m->value.counter, got_m->value.counter);
    }
  }

  dispatched_reset();
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(families); i++) {
    metric_family_metric_reset(&families[i]);
    label_set_reset(&families[i].resource);
  }
  return 0;
}

DEF_TEST(parse_packet_metric_errors) {
  struct {
    char const *name;
    uint8_t data[48];
    size_t data_len;
    int want_status;
    size_t want_dispatched;
  } cases[] = {
      {
          .name = "value without family",
          .data = {0x03, 0x21, 0x00, 0x0c, 0, 0, 0, 0, 0, 0, 0, 0x2a},
          .data_len = 12,
          .want_status = -1,
      },
      {
          .name = "label with empty name and non-empty value",
          .data = {0x03, 0x20, 0x00, 0x07, 0x00, 'x', 0x00},
          .data_len = 7,
          .want_status = -1,
      },
      {
          .name = "label reset",
          .data = {0x03, 0x20, 0x00, 0x06, 0x00, 0x00},
          .data_len = 6,
      },
      {
          .name = "metrics of unknown type are skipped",
          .data = {/* type */ 0x03,
                   0x13,
                   0x00,
                   0x06,
                   0xff,
                   0xff,
                   /* name */ 0x03,
                   0x10,
                   0x00,
                   0x06,
                   'x',
                   0x00,
                   /* value */ 0x03,
                   0x21,
                   0x00,
                   0x0c,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0x2a},
          .data_len = 24,
      },
      {
          .name = "known type",
          .data = {/* resource attribute */ 0x03,
                   0x00,
                   0x00,
                   0x08,
                   'a',
                   0x00,
                   'b',
                   0x00,
                   /* type */ 0x03,
                   0x13,
                   0x00,
                   0x06,
                   0x00,
                   0x02,
                   /* name */ 0x03,
                   0x10,
                   0x00,
                   0x06,
                   'x',
                   0x00,
                   /* time (high resolution) */ 0x00,
                   0x08,
                   0x00,
                   0x0c,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0x2a,
                   /* value */ 0x03,
                   0x21,
                   0x00,
                   0x0c,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0x2a},
          .data_len = 44,
          .want_dispatched = 1,
      },
      {
          .name = "metric without a timestamp",
          .data = {/* resource attribute */ 0x03,
                   0x00,
                   0x00,
                   0x08,
                   'a',
                   0x00,
                   'b',
                   0x00,
                   /* type */ 0x03,
                   0x13,
                   0x00,
                   0x06,
                   0x00,
                   0x02,
                   /* name */ 0x03,
                   0x10,
                   0x00,
                   0x06,
                   'x',
                   0x00,
                   /* value */ 0x03,
                   0x21,
                   0x00,
                   0x0c,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0x2a},
          .data_len = 32,
          .want_dispatched = 0,
      },
      {
          .name = "family without resource attributes",
          .data = {/* type */ 0x03,
                   0x13,
                   0x00,
                   0x06,
                   0x00,
                   0x02,
                   /* name */ 0x03,
                   0x10,
                   0x00,
                   0x06,
                   'x',
                   0x00,
                   /* value */ 0x03,
                   0x21,
                   0x00,
                   0x0c,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0x2a},
          .data_len = 24,
          .want_dispatched = 0,
      },
      {
          .name = "family with an empty name",
          .data = {/* resource attribute */ 0x03,
                   0x00,
                   0x00,
                   0x08,
                   'a',
                   0x00,
                   'b',
                   0x00,
                   /* type */ 0x03,
                   0x13,
                   0x00,
                   0x06,
                   0x00,
                   0x02,
                   /* name (empty string) */ 0x03,
                   0x10,
                   0x00,
                   0x05,
                   0x00,
                   /* value */ 0x03,
                   0x21,
                   0x00,
                   0x0c,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0,
                   0x2a},
          .data_len = 31,
          .want_dispatched = 0,
      },
  };

  for (size_t i = 0; i < STATIC_ARRAY_SIZE(cases); i++) {
    printf("# Case %" PRIsz ": %s\n", i, cases[i].name);
    dispatched_reset();

    sockent_t se = {0};
    EXPECT_EQ_INT(
        cases[i].want_status,
        parse_packet(&se, cases[i].data, cases[i].data_len, 0, NULL, NULL));
    EXPECT_EQ_INT(cases[i].want_dispatched, dispatched_num);
  }

  dispatched_reset();
  return 0;
}

int main(void) {
  fake_plugin_dispatch_metric_family(test_dispatch_metric_family);

  RUN_TEST(parse_packet);
  RUN_TEST(parse_part_number);
  RUN_TEST(parse_packet_short_number_part);
  RUN_TEST(parse_packet_absolute_metric);
  RUN_TEST(reconnect_dns_failure_with_valid_fd);
  RUN_TEST(reconnect_dns_failure_no_fd);
  RUN_TEST(metric_family_roundtrip);
  RUN_TEST(parse_packet_metric_errors);

  END_TEST;
}
