// Talking to NVIDIA's firmware on the GSP: two ring buffers in our memory, which it reads
// and writes by DMA. We put messages ("RPCs") in the command queue and ring its doorbell; it
// answers, and sends events, in the status queue. 129 pages in all:
//   page 0          a page table: where each of the 129 pages is, for the GSP
//   0x1000 (64 pages) the command queue: a header page, then 63 4 KB slots
//   0x41000 (64 pages) the status queue, laid out the same
// Each queue's header says where its writer is; the reader's position is kept in the other
// queue's header page (at rx_offset). A message takes one or more slots: 16 bytes of
// transport header, 32 of RPC header, then its body.
// Ported from llm.asm's r610_rpc.asm (queue_init, queue_push, queue_pop, rpc_wire), for the
// R610 (610.43.02) firmware.
#include "nvidia.h"

enum { PAGES = 129, CMDQ = 0x1000, STATQ = 0x41000, SLOTS = 63, MSG_MAX = 65536,
       QUEUE_HEAD0 = 0x110c00 };       // the GSP's doorbell

typedef struct { u32 version, size, msg_size, count, write, flags, rx_offset, entries; } QHEAD;

static QHEAD *head(MSGQ *q, u32 at) { return (QHEAD *)(q->mem + at); }
static volatile u32 *reader(MSGQ *q, u32 at) { return (volatile u32 *)(q->mem + at + head(q, at)->rx_offset); }

static int header_ok(QHEAD *h) {
    return h->version == 0 && h->size == 0x40000 && h->msg_size == 4096 && h->count == SLOTS &&
           h->write < SLOTS && (h->flags & 1) && h->entries == 4096 && !(h->rx_offset & 3) &&
           h->rx_offset >= 32 && h->rx_offset <= 4096 - 4;
}

int nv_msgq_init(MSGQ *q, NV *nv) {
    q->nv = nv;
    q->tx_seq = q->rpc_seq = 0;
    q->mem = nv_dma_alloc(nv, PAGES * 4096, &q->mem_dev);
    q->msg = malloc(MSG_MAX);
    if (!q->mem || !q->msg) return 0;
    u64 *pt = (u64 *)q->mem;
    for (int i = 0; i < PAGES; i++) pt[i] = q->mem_dev + i * 4096;
    QHEAD *c = head(q, CMDQ);                   // ours; the GSP sets up the status queue itself
    c->size = 0x40000; c->msg_size = 4096; c->count = SLOTS; c->flags = 1; c->rx_offset = 32; c->entries = 4096;
    return 1;
}

// A message's size in the queue: its headers and body, rounded up to 8 bytes.
static u32 wire_size(u32 rpc_length) { return (rpc_length - 32 + 55) & ~7u; }

int nv_rpc_send(MSGQ *q, u32 function, const void *body, u32 len) {
    if (len > MSG_MAX - 48) return 0;
    u32 *w = (u32 *)q->msg;
    u32 total = wire_size(len + 32);
    memset(q->msg, 0, total);
    w[0] = 0xc0000001;                          // transport header (MCTP + NVDM)
    w[1] = 0x2510de7e;
    w[3] = q->tx_seq;
    w[4] = 0x03000000;                          // RPC header: version,
    w[5] = 0x43505256;                          //   "VRPC",
    w[6] = len + 32;                            //   length,
    w[7] = function;
    w[8] = w[9] = 0xffffffff;                   //   result (filled in by the GSP)
    w[10] = q->rpc_seq;
    memcpy(q->msg + 48, body, len);
    u64 x = 0;                                  // checksum: everything XORed together
    for (u32 i = 0; i < total; i += 8) x ^= *(u64 *)(q->msg + i);
    w[2] = (u32)x ^ (u32)(x >> 32);

    // Room? The GSP's reading position is in the status queue's header (before the GSP has
    // set that up, in ours, still 0).
    QHEAD *c = head(q, CMDQ);
    u32 rd = header_ok(head(q, STATQ)) ? *reader(q, STATQ) : *reader(q, CMDQ);
    if (c->write >= SLOTS || rd >= SLOTS) return 0;
    u32 used = (c->write + SLOTS - rd) % SLOTS, slots = (total + 4095) / 4096;
    if (slots > SLOTS - 1 - used) { nv_say("command queue full"); return 0; }
    u32 slot = c->write;
    for (u32 done = 0; done < total; done += 4096) {
        u32 n = total - done < 4096 ? total - done : 4096;
        memcpy(q->mem + CMDQ + (slot + 1) * 4096, q->msg + done, n);
        slot = (slot + 1) % SLOTS;
    }
    __asm__ volatile("mfence" ::: "memory");
    c->write = slot;
    __asm__ volatile("mfence" ::: "memory");
    if (q->nv->bar0) nv_wr(q->nv, QUEUE_HEAD0, 0);   // ring the doorbell
    q->tx_seq++;
    q->rpc_seq++;
    return 1;
}

int nv_status_ready(MSGQ *q) { return header_ok(head(q, STATQ)); }

u32 nv_rpc_receive(MSGQ *q) {
    QHEAD *s = head(q, STATQ);
    if (!header_ok(s)) return 0;
    volatile u32 *my = reader(q, CMDQ);         // our reading position, in our queue's header page
    u32 rd = *my;
    if (rd >= SLOTS || rd == s->write) return 0;
    __asm__ volatile("lfence" ::: "memory");
    u32 len = *(volatile u32 *)(q->mem + STATQ + (rd + 1) * 4096 + 24);
    if (len < 32 || len > MSG_MAX - 16) return 0;
    u32 total = wire_size(len), slot = rd;
    for (u32 done = 0; done < total; done += 4096) {
        u32 n = total - done < 4096 ? total - done : 4096;
        memcpy(q->msg + done, q->mem + STATQ + (slot + 1) * 4096, n);
        slot = (slot + 1) % SLOTS;
    }
    __asm__ volatile("mfence" ::: "memory");
    *my = slot;
    return *(u32 *)(q->msg + 16 + 12);
}
