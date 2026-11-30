// SPDX-License-Identifier: GPL-2.0
/*
 * forkop_relay — экземпляры kernel-релея (спека §3.2).
 *
 *   WG -> 127.0.0.1:listen -> [c2s: encode + кадр] -> udp_tunnel_xmit -> сервер
 *   сервер -> encap_rcv (softirq, только очередь) -> [s2c: кадр + decode] -> WG
 *
 * Каркас (сокеты, encap, xmit, teardown) скопирован из kmod/awg-proxy/src/proxy.c
 * сознательно, без общего кода (§3.6). Приём ответа сервера — строго через
 * encap_rcv: обычный recvmsg на remote-сокете даёт Keenetic FASTNAT/PPE
 * забрать поток в offload и терять ответ (proxy.h awg-proxy, §5).
 */
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/kthread.h>
#include <linux/mutex.h>
#include <linux/net.h>
#include <linux/socket.h>
#include <linux/random.h>
#include <linux/delay.h>
#include <linux/udp.h>
#include <linux/ip.h>
#include <linux/netdevice.h>
#include <linux/nsproxy.h>
#include <linux/version.h>
#include <net/net_namespace.h>
#include <net/sock.h>
#include <net/udp.h>
#include <net/udp_tunnel.h>
#include <net/route.h>
#include <net/ip.h>

#include "relay.h"

static struct forkopr_relay relays[FORKOPR_MAX_RELAYS];
static DEFINE_MUTEX(relay_mutex);
static struct net_device *xmit_dev;

static u32 krng_next(void *ctx) { return get_random_u32(); }
static const struct forkopr_rng krng = { .next = krng_next };

/* ---- dummy netdev: udp_tunnel_xmit_skb трогает skb->dev->tstats ---- */

static void xmit_dev_setup(struct net_device *dev) { }

int forkopr_xmit_dev_create(void)
{
	xmit_dev = alloc_netdev(0, "forkoprelay", NET_NAME_UNKNOWN, xmit_dev_setup);
	if (!xmit_dev)
		return -ENOMEM;
	xmit_dev->tstats = netdev_alloc_pcpu_stats(struct pcpu_sw_netstats);
	if (!xmit_dev->tstats) {
		free_netdev(xmit_dev);
		xmit_dev = NULL;
		return -ENOMEM;
	}
	return 0;
}

void forkopr_xmit_dev_destroy(void)
{
	if (!xmit_dev)
		return;
	free_percpu(xmit_dev->tstats);
	free_netdev(xmit_dev);
	xmit_dev = NULL;
}

/*
 * Отправка серверу через udp_tunnel_xmit_skb (как send4 в WG). Зовётся из
 * трёх process-контекстов — c2s, s2c (Binding Success), work (keepalive);
 * допущение awg-proxy «только c2s» здесь снято: dst_cache per-cpu под
 * local_bh_disable безопасен из любого process-контекста.
 */
static int relay_send_remote(struct forkopr_relay *r, const u8 *buf, int len, u8 kind)
{
	int headroom = sizeof(struct iphdr) + sizeof(struct udphdr) + MAX_HEADER;
	struct sock *sk = r->remote_sock->sk;
	__be16 sport = inet_sk(sk)->inet_sport;
	__be32 daddr;
	struct flowi4 fl = {};
	struct sk_buff *skb;
	struct rtable *rt;

	memcpy(&daddr, r->cfg.target_ip, 4);
	fl.daddr = daddr;
	fl.fl4_dport = htons(r->cfg.target_port);
	fl.fl4_sport = sport;
	fl.flowi4_proto = IPPROTO_UDP;
	fl.flowi4_mark = r->cfg.fwmark;

	skb = alloc_skb(len + headroom + (r->cfg.bridge ? 8 : 0), GFP_KERNEL);
	if (!skb)
		return -ENOMEM;
	skb_reserve(skb, headroom);
	if (r->cfg.bridge) {
		u8 *tag = skb_put(skb, 8);

		memcpy(tag, "FKR1", 4);
		tag[4] = kind;
		memset(tag + 5, 0, 3);
	}
	memcpy(skb_put(skb, len), buf, len);

	local_bh_disable();
	rt = dst_cache_get_ip4(&r->tx_dst_cache, &fl.saddr);
	if (!rt) {
		rt = ip_route_output_flow(r->net, &fl, sk);
		if (IS_ERR(rt)) {
			long err = PTR_ERR(rt);

			local_bh_enable();
			kfree_skb(skb);
			pr_warn_ratelimited("forkop_relay: no route to %pI4: %ld\n", &daddr, err);
			return (int)err;
		}
		dst_cache_set_ip4(&r->tx_dst_cache, &rt->dst, fl.saddr);
	}
	skb->dev = xmit_dev;
	skb->mark = r->cfg.fwmark;
	skb->ignore_df = 1;
	/* 4.9: 12 аргументов; rt и skb поглощаются на любом пути. */
	udp_tunnel_xmit_skb(rt, sk, skb, fl.saddr, daddr, 0,
			    ip4_dst_hoplimit(&rt->dst), 0, sport,
			    htons(r->cfg.target_port), false, false
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 17, 0)
			    , 0
#endif
			    );
	local_bh_enable();

	atomic_inc(&r->tx_pkts);
	atomic64_add(len, &r->tx_bytes);
	return 0;
}

/* send_remote для трансформации (forkopr_tctx): служебка серверу. */
static int send_remote_cb(void *relay, const u8 *buf, int len)
{
	return relay_send_remote(relay, buf, len, 0);
}

static void relay_send_client(struct forkopr_relay *r, u8 *buf, int len)
{
	struct sockaddr_in to;
	struct msghdr msg = {};
	struct kvec iov = { .iov_base = buf, .iov_len = len };

	spin_lock(&r->client_lock);
	if (!r->has_client) {
		spin_unlock(&r->client_lock);
		return; /* WG ещё ничего не слал — отвечать некуда */
	}
	to = r->client_addr;
	spin_unlock(&r->client_lock);
	msg.msg_name = &to;
	msg.msg_namelen = sizeof(to);
	kernel_sendmsg(r->listen_sock, &msg, &iov, 1, len);
}

/* ---- c2s ---- */

static int c2s_thread_fn(void *data)
{
	struct forkopr_relay *r = data;
	const struct forkopr_transform *t = r->cfg.t;
	u8 *payload = r->c2s_buf + FORKOPR_HEADROOM_MAX;

	while (!kthread_should_stop()) {
		struct msghdr msg = {};
		struct kvec iov = { .iov_base = payload, .iov_len = FORKOPR_PKT_MAX };
		struct sockaddr_in from;
		int n, out;
		u8 *start, kind;

		msg.msg_name = &from;
		msg.msg_namelen = sizeof(from);
		n = kernel_recvmsg(r->listen_sock, &msg, &iov, 1, FORKOPR_PKT_MAX, 0);
		if (kthread_should_stop())
			break;
		if (n < 0) {
			if (n == -ERESTARTSYS || n == -EINTR || n == -ESHUTDOWN ||
			    n == -EBADF || n == -EPIPE)
				break;
			msleep(10);
			continue;
		}
		if (msg.msg_flags & MSG_TRUNC) {
			atomic_inc(&r->trunc);
			continue;
		}
		if (n < 4) {
			cond_resched();
			continue;
		}

		spin_lock(&r->client_lock);
		r->client_addr = from;
		r->has_client = true;
		spin_unlock(&r->client_lock);

		kind = payload[0];
		if (kind == 1 && r->cfg.bridge)
			atomic_set(&r->handshake_pending, 1);
		out = t->encode(&r->tctx, payload, n, FORKOPR_PKT_MAX, &start);
		if (out < 0) {
			atomic_inc(&r->parse_err);
			continue;
		}
		relay_send_remote(r, start, out, kind);
		/*
		 * Ядро Keenetic без вытеснения (PREEMPT_NONE): при непрерывном входе
		 * поток не доходит до точки планирования, softirq ушёл в ksoftirqd,
		 * а тот не получает CPU — backlog loopback (netdev_max_backlog) молча
		 * переполняется. F472: без уступки 135 885 drops за 10 с, с ней 0.
		 */
		cond_resched();
	}
	return 0;
}

/* ---- s2c ---- */

static int encap_rcv(struct sock *sk, struct sk_buff *skb)
{
	struct forkopr_relay *r = rcu_dereference_sk_user_data(sk);
	const struct udphdr *uh;
	__be32 target;

	if (unlikely(!r) || !READ_ONCE(r->active))
		goto drop;
	if (unlikely(!pskb_may_pull(skb, sizeof(struct udphdr))))
		goto drop;
	uh = (const struct udphdr *)skb->data;
	memcpy(&target, r->cfg.target_ip, 4);
	if (ip_hdr(skb)->saddr != target || uh->source != htons(r->cfg.target_port))
		goto drop;
	__skb_pull(skb, sizeof(struct udphdr));
	if (skb_queue_len(&r->rx_queue) >= FORKOPR_RXQ_MAX) {
		atomic_inc(&r->rxq_drop);
		goto drop;
	}
	skb_queue_tail(&r->rx_queue, skb);
	wake_up(&r->rx_wait);
	return 0;
drop:
	kfree_skb(skb);
	return 0;
}

static int s2c_thread_fn(void *data)
{
	struct forkopr_relay *r = data;
	u8 *buf = r->s2c_buf;

	while (!kthread_should_stop()) {
		struct sk_buff *skb;
		int n, off = 0, out;

		wait_event_interruptible(r->rx_wait,
			!skb_queue_empty(&r->rx_queue) || kthread_should_stop());
		if (kthread_should_stop())
			break;
		skb = skb_dequeue(&r->rx_queue);
		if (!skb)
			continue;
		n = skb->len;
		if (n <= 0 || n > FORKOPR_PKT_MAX || skb_copy_bits(skb, 0, buf, n) < 0) {
			atomic_inc(&r->trunc);
			kfree_skb(skb);
			continue;
		}
		kfree_skb(skb);
		atomic_inc(&r->rx_pkts);
		atomic64_add(n, &r->rx_bytes);

		out = r->cfg.t->decode(&r->tctx, buf, n, &off);
		if (out < 0)
			atomic_inc(&r->parse_err);
		else if (out > 0) {
			/* A decoded WG reply acknowledges the proxied transport, unlike
			 * an unrelated STUN keepalive. The bridge consumes this tag. */
			if (r->cfg.bridge && atomic_xchg(&r->handshake_pending, 0))
				relay_send_remote(r, buf, 0, 0x80);
			relay_send_client(r, buf + off, out);
		}
		cond_resched(); /* F472, см. c2s */
	}
	return 0;
}

/* ---- таймер трансформации: work взводится в add и перевзводит сам себя (§3.2) ---- */

static void timer_fn(struct work_struct *w)
{
	struct forkopr_relay *r = container_of(to_delayed_work(w), struct forkopr_relay, timer);

	if (!READ_ONCE(r->active))
		return;
	if (r->cfg.t->on_timer)
		r->cfg.t->on_timer(&r->tctx);
	schedule_delayed_work(&r->timer, r->timer_period);
}

/* ---- жизненный цикл ---- */

static int create_listen_socket(struct forkopr_relay *r)
{
	struct sockaddr_in a = {};
	int ret;

	ret = sock_create_kern(r->local_net, AF_INET, SOCK_DGRAM, IPPROTO_UDP, &r->listen_sock);
	if (ret)
		return ret;
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port = htons(r->cfg.listen_port);
	return kernel_bind(r->listen_sock, (struct sockaddr *)&a, sizeof(a));
}

/* Без connect(): на части ядер он шлёт 0-байтовый пробник — отпечаток
 * (история awg-proxy v1.1.6). Адрес назначения — в каждом xmit. */
static int create_remote_socket(struct forkopr_relay *r)
{
	struct sockaddr_in a = {};
	struct udp_tunnel_sock_cfg tcfg = {
		.sk_user_data = r,
		.encap_type = 1,
		.encap_rcv = encap_rcv,
	};
	int ret;

	ret = sock_create_kern(r->net, AF_INET, SOCK_DGRAM, IPPROTO_UDP, &r->remote_sock);
	if (ret)
		return ret;
	ip_sock_set_mtu_discover(r->remote_sock->sk, IP_PMTUDISC_DONT);
	r->remote_sock->sk->sk_mark = r->cfg.fwmark;
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	a.sin_port = htons(r->cfg.source_port);
	ret = kernel_bind(r->remote_sock, (struct sockaddr *)&a, sizeof(a));
	if (ret)
		return ret;
	setup_udp_tunnel_sock(r->net, r->remote_sock, &tcfg);
	return 0;
}

/* Порядок §3.2: active=false → RCU-отключение encap → потоки → work →
 * очередь → сокеты. Годится и для недостроенного экземпляра (откат add). */
static void relay_stop(struct forkopr_relay *r)
{
	WRITE_ONCE(r->active, false);
	if (r->remote_sock && r->remote_sock->sk) {
		struct sock *sk = r->remote_sock->sk;

		udp_sk(sk)->encap_type = 0;
		WRITE_ONCE(udp_sk(sk)->encap_rcv, NULL);
		rcu_assign_sk_user_data(sk, NULL);
		synchronize_net();
	}
	if (r->listen_sock)
		kernel_sock_shutdown(r->listen_sock, SHUT_RDWR);
	if (r->remote_sock)
		kernel_sock_shutdown(r->remote_sock, SHUT_RDWR);
	if (r->c2s_thread)
		kthread_stop(r->c2s_thread);
	if (r->s2c_thread)
		kthread_stop(r->s2c_thread);
	r->c2s_thread = r->s2c_thread = NULL;
	if (r->timer_period)
		cancel_delayed_work_sync(&r->timer);
	skb_queue_purge(&r->rx_queue);
	if (r->listen_sock)
		sock_release(r->listen_sock);
	if (r->remote_sock)
		sock_release(r->remote_sock);
	r->listen_sock = r->remote_sock = NULL;
	dst_cache_destroy(&r->tx_dst_cache);
	kfree(r->c2s_buf);
	kfree(r->s2c_buf);
	r->c2s_buf = r->s2c_buf = NULL;
	memzero_explicit(&r->cfg, sizeof(r->cfg)); /* ключ */
	if (r->local_net)
		put_net(r->local_net);
	if (r->net)
		put_net(r->net);
	r->local_net = r->net = NULL;
}

int forkopr_relay_add(char *line)
{
	struct forkopr_cfg cfg;
	struct forkopr_relay *r = NULL;
	int i, ret;

	ret = forkopr_config_parse(line, &cfg);
	if (ret) {
		memzero_explicit(&cfg, sizeof(cfg));
		return ret;
	}

	mutex_lock(&relay_mutex);
	for (i = 0; i < FORKOPR_MAX_RELAYS; i++) {
		if (relays[i].active && net_eq(relays[i].net, current->nsproxy->net_ns) &&
		    relays[i].cfg.listen_port == cfg.listen_port) {
			ret = -EEXIST;
			goto out;
		}
	}
	for (i = 0; i < FORKOPR_MAX_RELAYS; i++) {
		if (!relays[i].active) {
			r = &relays[i];
			break;
		}
	}
	if (!r) {
		ret = -ENOSPC;
		goto out;
	}

	memset(r, 0, sizeof(*r));
	r->cfg = cfg;
	spin_lock_init(&r->client_lock);
	skb_queue_head_init(&r->rx_queue);
	init_waitqueue_head(&r->rx_wait);
	INIT_DELAYED_WORK(&r->timer, timer_fn);
	r->tctx.priv = r->cfg.tpriv;
	r->tctx.rng = &krng;
	r->tctx.send_remote = send_remote_cb;
	r->tctx.relay = r;
	memcpy(r->tctx.peer_ip, r->cfg.target_ip, 4);
	r->tctx.peer_port[0] = r->cfg.target_port >> 8;
	r->tctx.peer_port[1] = r->cfg.target_port & 0xFF;
	if (r->cfg.t->timer_ms && r->cfg.t->timer_ms(r->cfg.tpriv))
		r->timer_period = msecs_to_jiffies(r->cfg.t->timer_ms(r->cfg.tpriv));
	if (r->cfg.t->init)
		r->cfg.t->init(&r->tctx);

	/* Буферы здесь, не в потоке: иначе отказ kmalloc — слот-зомби (§3.2). */
	r->c2s_buf = kmalloc(FORKOPR_HEADROOM_MAX + FORKOPR_PKT_MAX, GFP_KERNEL);
	r->s2c_buf = kmalloc(FORKOPR_PKT_MAX, GFP_KERNEL);
	if (!r->c2s_buf || !r->s2c_buf) {
		ret = -ENOMEM;
		goto fail;
	}
	ret = dst_cache_init(&r->tx_dst_cache, GFP_KERNEL);
	if (ret)
		goto fail;
	r->net = get_net(current->nsproxy->net_ns);
	if (cfg.local_netns >= 0) {
		r->local_net = get_net_ns_by_fd(cfg.local_netns);
		if (IS_ERR(r->local_net)) {
			ret = PTR_ERR(r->local_net);
			r->local_net = NULL;
			goto fail;
		}
	} else {
		r->local_net = get_net(r->net);
	}
	if (!ns_capable(r->net->user_ns, CAP_NET_ADMIN) ||
	    !ns_capable(r->local_net->user_ns, CAP_NET_ADMIN)) {
		ret = -EPERM;
		goto fail;
	}
	ret = create_listen_socket(r);
	if (ret)
		goto fail;
	ret = create_remote_socket(r);
	if (ret)
		goto fail;

	r->active = true;
	r->c2s_thread = kthread_run(c2s_thread_fn, r, "forkopr_c2s/%u", cfg.listen_port);
	if (IS_ERR(r->c2s_thread)) {
		ret = PTR_ERR(r->c2s_thread);
		r->c2s_thread = NULL;
		goto fail;
	}
	r->s2c_thread = kthread_run(s2c_thread_fn, r, "forkopr_s2c/%u", cfg.listen_port);
	if (IS_ERR(r->s2c_thread)) {
		ret = PTR_ERR(r->s2c_thread);
		r->s2c_thread = NULL;
		goto fail;
	}
	if (r->timer_period)
		schedule_delayed_work(&r->timer, r->timer_period);
	pr_info("forkop_relay: 127.0.0.1:%u -> %pI4:%u\n", cfg.listen_port,
		cfg.target_ip, cfg.target_port);
	mutex_unlock(&relay_mutex);
	memzero_explicit(&cfg, sizeof(cfg));
	return 0;

fail:
	relay_stop(r);
out:
	mutex_unlock(&relay_mutex);
	memzero_explicit(&cfg, sizeof(cfg));
	return ret;
}

int forkopr_relay_del(u16 listen_port)
{
	int i, ret = -ENOENT;

	mutex_lock(&relay_mutex);
	for (i = 0; i < FORKOPR_MAX_RELAYS; i++) {
		if (relays[i].active && net_eq(relays[i].net, current->nsproxy->net_ns) &&
		    relays[i].cfg.listen_port == listen_port) {
			relay_stop(&relays[i]);
			ret = 0;
			break;
		}
	}
	mutex_unlock(&relay_mutex);
	return ret;
}

void forkopr_relay_cleanup(void)
{
	int i;

	mutex_lock(&relay_mutex);
	for (i = 0; i < FORKOPR_MAX_RELAYS; i++)
		if (relays[i].active)
			relay_stop(&relays[i]);
	mutex_unlock(&relay_mutex);
}

/* Строка на экземпляр, ключ не выводится (§3.3). */
int forkopr_relay_list(char *buf, int buflen)
{
	int i, len = 0;

	mutex_lock(&relay_mutex);
	for (i = 0; i < FORKOPR_MAX_RELAYS && len < buflen - 256; i++) {
		struct forkopr_relay *r = &relays[i];
		char desc[64] = "";

		if (!r->active || !net_eq(r->net, current->nsproxy->net_ns))
			continue;
		if (r->cfg.t->describe)
			r->cfg.t->describe(r->cfg.tpriv, desc, sizeof(desc));
		len += snprintf(buf + len, buflen - len,
			"127.0.0.1:%u %pI4:%u transform=%s %s rx=%lld tx=%lld rx_pkt=%d tx_pkt=%d parse_err=%d rxq_drop=%d trunc=%d\n",
			r->cfg.listen_port, r->cfg.target_ip, r->cfg.target_port,
			r->cfg.t->name, desc,
			(long long)atomic64_read(&r->rx_bytes),
			(long long)atomic64_read(&r->tx_bytes),
			atomic_read(&r->rx_pkts), atomic_read(&r->tx_pkts),
			atomic_read(&r->parse_err), atomic_read(&r->rxq_drop),
			atomic_read(&r->trunc));
	}
	mutex_unlock(&relay_mutex);
	return len;
}
