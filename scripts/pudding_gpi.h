/*
 * Qualcomm GPI DMA (QUP wrapper GSI engine) for GSI-only I2C serial engines on SM8850.
 * Ported from data-a-live bsd/dev/pandora_gpi.h (verified on SM8850 QUP1 SE5 0x0a94000 / bq27z561@55).
 */
#ifndef PUDDING_GPI_H
#define PUDDING_GPI_H

#include <stdint.h>
#include <stdbool.h>
#include <mach/vm_types.h>

#define PGPI_EL_SIZE       16u

#define PGPI_TRE_CHAIN     (1u << 0)
#define PGPI_TRE_IEOB      (1u << 8)
#define PGPI_TRE_IEOT      (1u << 9)
#define PGPI_TRE_BEI       (1u << 10)
#define PGPI_TRE_LINK      (1u << 11)
#define PGPI_TRE_DMA       0x10u
#define PGPI_TRE_IMM       0x11u
#define PGPI_TRE_GO        0x20u
#define PGPI_TRE_CONFIG0   0x22u

#define PGPI_I2C_WRITE     1u
#define PGPI_I2C_READ      2u

#define PGPI_EV_XFER_DONE  0x22u
#define PGPI_EV_IMMEDIATE  0x30u
#define PGPI_EV_QUP_NOTIF  0x31u
#define PGPI_CODE_SUCCESS  1u
#define PGPI_CODE_EOT      2u
#define PGPI_CODE_EOB      4u
#define PGPI_CODE_ERROR    16u

typedef struct {
	uint32_t w[4];
} PgpiTre;

typedef struct {
	uint8_t clk_div, t_high, t_low, t_cycle;
} PgpiI2cClock;

static inline PgpiTre
pgpi_i2c_config0(const PgpiI2cClock *c)
{
	PgpiTre t;
	t.w[0] = (uint32_t)c->t_low | ((uint32_t)c->t_high << 8) | ((uint32_t)c->t_cycle << 16) | (3u << 24);
	t.w[1] = 0;
	t.w[2] = c->clk_div & 0xfffu;
	t.w[3] = (PGPI_TRE_CONFIG0 << 16) | PGPI_TRE_CHAIN;
	return t;
}

static inline PgpiTre
pgpi_i2c_go(uint32_t op, uint8_t addr, int stretch, uint32_t rx_len, int link)
{
	PgpiTre t;
	t.w[0] = (op & 0x1fu) | ((uint32_t)(addr & 0x7fu) << 8) | (stretch ? (1u << 26) : 0u);
	t.w[1] = 0;
	t.w[2] = rx_len & 0xffffffu;
	t.w[3] = (PGPI_TRE_GO << 16) | (link ? PGPI_TRE_LINK : PGPI_TRE_CHAIN);
	return t;
}

static inline PgpiTre
pgpi_dma(uint64_t pa, uint32_t len)
{
	PgpiTre t;
	t.w[0] = (uint32_t)pa;
	t.w[1] = (uint32_t)(pa >> 32);
	t.w[2] = len & 0xffffffu;
	t.w[3] = (PGPI_TRE_DMA << 16) | PGPI_TRE_IEOT;
	return t;
}

static inline PgpiTre
pgpi_imm(const uint8_t *data, uint32_t len)
{
	PgpiTre t = {{0, 0, len & 0xffffffu, (PGPI_TRE_IMM << 16) | PGPI_TRE_IEOT}};
	for (uint32_t i = 0; i < len && i < 8; i++) {
		t.w[i / 4] |= (uint32_t)data[i] << (8 * (i % 4));
	}
	return t;
}

typedef struct {
	uint64_t tre;
	uint32_t length, code, status, type, chid;
} PgpiEvent;

static inline PgpiEvent
pgpi_event(const uint32_t w[4])
{
	PgpiEvent e;
	e.tre = (uint64_t)w[0] | ((uint64_t)w[1] << 32);
	e.length = w[2] & 0xffffffu;
	e.code = w[2] >> 24;
	e.status = w[3] & 0xffffu;
	e.type = (w[3] >> 16) & 0xffu;
	e.chid = w[3] >> 24;
	return e;
}

typedef struct {
	vm_offset_t regs;
	uint32_t ee_offset;
	uint32_t gpii, seid, proto;
	vm_offset_t mem;
	uint64_t mem_pa;
	uint32_t tx_wp, rx_wp;
	uint32_t ev_rp;
	uint32_t ev_wp;
	bool open;
	bool owned;
	bool quiet;
} PuddingGpi;

int pudding_gpi_open(PuddingGpi *g, uint64_t block_pa, uint32_t block_len, uint32_t ee_offset,
    uint32_t gpii, uint32_t seid, uint32_t proto);
int pudding_gpi_i2c(PuddingGpi *g, const PgpiI2cClock *clk, uint8_t addr, const uint8_t *w,
    unsigned nw, uint8_t *r, unsigned nr);
void pudding_gpi_close(PuddingGpi *g);

#endif
