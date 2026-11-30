/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Протокол Phobos (клиент, версия 1): кодирование пакета, кадры STUN/RTP,
 * служебка STUN. Чистые функции без состояния ядра — собираются и в модуле,
 * и в хост-тестах. Независимая реализация по описанию провода (спека §3.7),
 * не порт кода wg-obfuscator (GPL-3, §3.8).
 */
#ifndef FORKOPR_PHOBOS_H
#define FORKOPR_PHOBOS_H

#include "common.h"

#define FORKOPR_KEY_MAX        255
#define FORKOPR_PAD_TOTAL_MAX  1024
#define FORKOPR_PAD_HS_MAX     512
#define FORKOPR_STUN_HDR       24
#define FORKOPR_RTP_HDR        12
#define FORKOPR_FRAME_MAX      FORKOPR_STUN_HDR
#define FORKOPR_STUN_REQ_LEN   28   /* 20 + FINGERPRINT 8 */
#define FORKOPR_STUN_OK_LEN    40   /* 20 + XOR-MAPPED-ADDRESS 12 + FINGERPRINT 8 */

enum forkopr_mask {
	FORKOPR_MASK_NONE = 0,
	FORKOPR_MASK_STUN,
	FORKOPR_MASK_MEDIA,
};

struct forkopr_phobos_cfg {
	u8 key[FORKOPR_KEY_MAX];
	int key_len;         /* 1..FORKOPR_KEY_MAX, эффективный ключ */
	int max_dummy;       /* 0..1024 */
	int obf_bytes;       /* эффективный obfuscate-bytes, 0 = весь пакет */
	enum forkopr_mask mask;
};

struct forkopr_rtp_state {
	u16 seq;
	u32 ts;
	u32 ssrc;
	u16 ts_step;
	u8 pt;
};

/* Что пришло от сервера после снятия кадра. */
enum forkopr_in {
	FORKOPR_IN_DATA,      /* закодированный пакет: buf[off .. off+plen) */
	FORKOPR_IN_BIND_REQ,  /* Binding Request сервера — ответить Binding Success */
	FORKOPR_IN_BIND_OK,   /* Binding Success сервера — поглотить */
	FORKOPR_IN_DROP,      /* не разобралось — поглотить со счётчиком */
};

void forkopr_crc8_init(void);
void forkopr_keystream_xor(u8 *buf, int n, const u8 *key, int key_len);
u32 forkopr_crc32(const u8 *p, int n);

/* encode: пакет WG в buf[0..len), cap — место в буфере от buf.
 * Возвращает новую длину или -EINVAL. */
int forkopr_encode(const struct forkopr_phobos_cfg *cfg, u8 *buf, int len, int cap,
		 const struct forkopr_rng *rng);
/* decode: возвращает длину пакета WG или -EINVAL. */
int forkopr_decode(const struct forkopr_phobos_cfg *cfg, u8 *buf, int len);

int forkopr_stun_frame(u8 *hdr, int payload_len, const struct forkopr_rng *rng);
void forkopr_rtp_init(struct forkopr_rtp_state *st, const struct forkopr_rng *rng);
int forkopr_rtp_frame(u8 *hdr, struct forkopr_rtp_state *st);

enum forkopr_in forkopr_unframe(enum forkopr_mask mask, const u8 *buf, int len,
			    int *off, int *plen);

int forkopr_stun_binding_request(u8 *out, const struct forkopr_rng *rng);
/* addr, port — адрес отправителя запроса в сетевом порядке байт. */
int forkopr_stun_binding_success(u8 *out, const u8 *req, int req_len,
			       const u8 addr[4], const u8 port[2]);

#endif
