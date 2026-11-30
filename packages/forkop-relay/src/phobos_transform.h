/* SPDX-License-Identifier: GPL-2.0 */
/* Трансформация Phobos (спека §3.5, §3.7) поверх примитивов phobos.h. */
#ifndef FORKOPR_PHOBOS_TRANSFORM_H
#define FORKOPR_PHOBOS_TRANSFORM_H

#include "phobos.h"
#include "transform.h"

struct forkopr_phobos_priv {
	struct forkopr_phobos_cfg cfg;
	struct forkopr_rtp_state rtp;     /* MEDIA; меняет только c2s */
	bool have_key;
	bool have_mask;
	bool have_obf;
	bool hs_done;                   /* был type 2 в любом направлении */
};

extern const struct forkopr_transform forkopr_phobos_transform;

#endif
