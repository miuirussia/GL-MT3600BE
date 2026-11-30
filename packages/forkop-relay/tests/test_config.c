/* Хост-тесты разбора строки add (спека §3.3). */
#include <assert.h>
#include <stdio.h>
#include "../src/config.h"
#include "../src/phobos_transform.h"

static int parse(const char *s, struct forkopr_cfg *c)
{
	char buf[FORKOPR_LINE_MAX];

	strcpy(buf, s);
	return forkopr_config_parse(buf, c);
}

int main(void)
{
	struct forkopr_cfg c;
	const struct forkopr_phobos_priv *p = (const void *)c.tpriv;
	u16 port;

	assert(parse("127.0.0.1:39001 176.109.110.182:51900 transform=phobos key=6b3d masking=media max-dummy=4 obfuscate-bytes=16", &c) == 0);
	assert(c.listen_port == 39001 && c.target_port == 51900);
	assert(c.target_ip[0] == 176 && c.target_ip[3] == 182);
	assert(c.t == &forkopr_phobos_transform);
	assert(p->cfg.key_len == 2 && p->cfg.key[0] == 0x6b && p->cfg.key[1] == 0x3d);
	assert(p->cfg.mask == FORKOPR_MASK_MEDIA && p->cfg.max_dummy == 4 && p->cfg.obf_bytes == 16);

	assert(c.local_netns == -1 && c.source_port == 0 && c.fwmark == 0);
	assert(parse("127.0.0.1:39001 1.2.3.4:51900 transform=phobos key=6b masking=stun local-netns=7 source-port=45000 fwmark=2147483647", &c) == 0);
	assert(c.local_netns == 7 && c.source_port == 45000 && c.fwmark == 2147483647);
	assert(parse("127.0.0.1:39001 1.2.3.4:51900 transform=phobos key=6b masking=stun local-netns=-1", &c) == -EINVAL);
	assert(parse("127.0.0.1:39001 1.2.3.4:51900 transform=phobos key=6b masking=stun fwmark=2147483648", &c) == -EINVAL);
	assert(parse("127.0.0.1:39001 1.2.3.4:51900 transform=phobos key=6b masking=stun source-port=65536", &c) == -EINVAL);
	assert(parse("127.0.0.1:39001 1.2.3.4:51900 transform=phobos key=6b masking=stun fwmark=999999999999999999999999999999999999999999999", &c) == -EINVAL);

	/* ключи трансформации могут идти до transform= — порядок не важен */
	assert(parse("127.0.0.1:39003 1.2.3.4:5 key=00 masking=stun transform=phobos", &c) == 0);
	assert(c.t == &forkopr_phobos_transform && p->cfg.mask == FORKOPR_MASK_STUN);
	/* transform= дважды — отказ */
	assert(parse("127.0.0.1:39003 1.2.3.4:5 transform=phobos transform=phobos key=00 masking=none", &c) == -EINVAL);

	/* max-dummy/obfuscate-bytes необязательны, по умолчанию 0 */
	assert(parse("127.0.0.1:39002 1.2.3.4:5 transform=phobos key=00 masking=none", &c) == 0);
	assert(p->cfg.max_dummy == 0 && p->cfg.obf_bytes == 0 && p->cfg.key[0] == 0);

	/* обязательные ключи */
	assert(parse("127.0.0.1:39002 1.2.3.4:5 key=00 masking=none", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.4:5 transform=phobos masking=none", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.4:5 transform=phobos key=00", &c) == -EINVAL);
	/* плохие значения */
	assert(parse("127.0.0.2:39002 1.2.3.4:5 transform=phobos key=00 masking=none", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 [::1]:5 transform=phobos key=00 masking=none", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.4:0 transform=phobos key=00 masking=none", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.256:5 transform=phobos key=00 masking=none", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.4:5 transform=dementia key=00 masking=none", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.4:5 transform=phobos key=0 masking=none", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.4:5 transform=phobos key=zz masking=none", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.4:5 transform=phobos key=00 masking=auto", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.4:5 transform=phobos key=00 masking=none max-dummy=1025", &c) == -EINVAL);
	assert(parse("127.0.0.1:39002 1.2.3.4:5 transform=phobos key=00 masking=none bind=eth3", &c) == -EINVAL);
	{
		char k[2 * 256 + 64] = "127.0.0.1:1 1.2.3.4:5 transform=phobos masking=none key=";
		int i, n = (int)strlen(k);
		for (i = 0; i < 2 * 256; i++) k[n + i] = 'a';
		k[n + 2 * 256] = 0;
		assert(parse(k, &c) == -EINVAL); /* 256 байт ключа > 255 */
	}
	assert(forkopr_parse_listen("127.0.0.1:39005", &port) == 0 && port == 39005);
	assert(forkopr_parse_listen("10.0.0.1:39005", &port) == -EINVAL);
	printf("test_config: OK\n");
	return 0;
}
