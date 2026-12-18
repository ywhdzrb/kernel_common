#ifndef __DEFRAG__H__
#define __DEFRAG__H__

#include <linux/skbuff.h>

#define MAX_DEFRAG_NUM 3

struct rx_defrag_desc {
	unsigned char sta_lut_index;
	unsigned char tid;
	unsigned char frag_num;
	unsigned short seq_num;
};

struct rx_defrag_node {
	struct list_head list;
	struct rx_defrag_desc desc;
	struct sk_buff_head skb_list;
	unsigned int msdu_len;
	unsigned char last_frag_num;
};

struct sprdwl_rx_defrag_entry {
	struct list_head list;
	struct sk_buff *skb_head;
	struct sk_buff *skb_last;
	/* 保护节点链表与节点的 skb_list，避免 RX 与 recover/deinit 并发访问 */
	spinlock_t lock;
};

int sprdwl_defrag_init(struct sprdwl_rx_defrag_entry *defrag_entry);
void sprdwl_defrag_deinit(struct sprdwl_rx_defrag_entry *defrag_entry);
void sprdwl_defrag_recover(struct sprdwl_rx_defrag_entry *defrag_entry,
			   u8 sta_lut_index);
struct sk_buff
*defrag_data_process(struct sprdwl_rx_defrag_entry *defrag_entry,
		     struct sk_buff *pskb);

#endif /*__DEFRAG__H__*/
