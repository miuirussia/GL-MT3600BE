/* SPDX-License-Identifier: GPL-2.0 */
/* PHOBOS_REFERENCE adapter for sing-box transport/phobos/codec_test.go. */
#include <stdlib.h>
#include "../src/phobos.h"

static u32 random_next(void *ctx)
{
	(void)ctx;
	return (u32)rand();
}

int main(int argc, char **argv)
{
	u8 buf[65536];
	struct forkopr_phobos_cfg cfg = { .max_dummy = 4 };
	struct forkopr_rng rng = { .next = random_next };
	unsigned int byte;
	int len = 0, i;

	if (argc != 5 || !argv[2][0] || strlen(argv[2]) > FORKOPR_KEY_MAX)
		return 2;
	cfg.key_len = strlen(argv[2]);
	memcpy(cfg.key, argv[2], cfg.key_len);
	cfg.obf_bytes = atoi(argv[3]);
	for (const char *p = argv[4]; *p; p += 2) {
		if (len >= 65000 || !p[1] || sscanf(p, "%2x", &byte) != 1)
			return 2;
		buf[len++] = byte;
	}
	forkopr_crc8_init();
	if (!strcmp(argv[1], "encode"))
		len = forkopr_encode(&cfg, buf, len, sizeof(buf), &rng);
	else if (!strcmp(argv[1], "decode"))
		len = forkopr_decode(&cfg, buf, len);
	else
		return 2;
	if (len < 0)
		return 3;
	for (i = 0; i < len; i++)
		printf("%02x", buf[i]);
	puts("");
	return 0;
}
