/* SPDX-License-Identifier: GPL-2.0 */
/* Разбор строки /proc/forkop_relay/add (спека §3.3). Чистая функция. */
#ifndef FORKOPR_CONFIG_H
#define FORKOPR_CONFIG_H

#include "transform.h"

#define FORKOPR_LINE_MAX 1024

struct forkopr_cfg {
	u16 listen_port;          /* 127.0.0.1:PORT, хостовый порядок */
	u8 target_ip[4];          /* сетевой порядок */
	int local_netns;         /* fd of the private WireGuard namespace; -1 = caller */
	u16 source_port;
	u32 fwmark;
	bool bridge;            /* tagged loopback transport for a userspace outbound */
	u16 target_port;          /* хостовый порядок */
	const struct forkopr_transform *t;
	/* состояние трансформации; в нём может быть ключ — затирать при снятии */
	u8 tpriv[FORKOPR_TPRIV_MAX] __attribute__((aligned(8)));
};

/* 0 или -EINVAL. line изменяется (токенизация на месте). */
int forkopr_config_parse(char *line, struct forkopr_cfg *cfg);
/* "127.0.0.1:PORT" -> порт; для del. */
int forkopr_parse_listen(const char *s, u16 *port);

#endif
