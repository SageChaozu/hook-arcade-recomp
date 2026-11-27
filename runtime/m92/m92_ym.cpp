// m92_ym.cpp - the YM2151 through ymfm (BSD-3-Clause, Aaron Giles), wired up
// the way MAME's ymfm_mame.h does it: timers and deferred mode writes go to
// the sound board's timeline.
#include "m92_sound.h"
#include "ymfm_opm.h"
#include <vector>
#include <cstring>

namespace {

struct YmIntf : public ymfm::ymfm_interface {
	M92Sound *s = nullptr;
	/* with no board (s null) it is a chip on its own: no timers, never busy */
	void ymfm_sync_mode_write(uint8_t data) override { if (s) m92_ym_defer(s, 1, data); else m_engine->engine_mode_write(data); }
	void ymfm_sync_check_interrupts() override
	{
		if (s && s->executing)
			m92_ym_defer(s, 2, 0);
		else
			m_engine->engine_check_interrupts();
	}
	void ymfm_set_timer(uint32_t tnum, int32_t clocks) override { if (s) m92_ym_set_timer(s, tnum, clocks); }
	void ymfm_update_irq(bool asserted) override { if (s) m92_ym_update_irq(s, asserted ? 1 : 0); }
	void ymfm_set_busy_end(uint32_t clocks) override { if (s) m92_ym_set_busy_end(s, clocks); }
	bool ymfm_is_busy() override { return s && m92_ym_is_busy(s) != 0; }
	ymfm::ymfm_engine_callbacks *engine() { return m_engine; }
};

struct Ym {
	YmIntf intf;
	ymfm::ym2151 chip;
	Ym() : chip(intf) {}
};

}

extern "C" {

void *ym2151_create(M92Sound *s)
{
	Ym *y = new Ym();
	y->intf.s = s;
	return y;
}

void ym2151_destroy(void *ym) { delete static_cast<Ym *>(ym); }
void ym2151_reset(void *ym) { static_cast<Ym *>(ym)->chip.reset(); }
void ym2151_write(void *ym, unsigned offset, uint8_t data) { static_cast<Ym *>(ym)->chip.write(offset, data); }
uint8_t ym2151_read(void *ym, unsigned offset) { return static_cast<Ym *>(ym)->chip.read(offset); }

void ym2151_generate(void *ym, int32_t *l, int32_t *r)
{
	ymfm::ym2151::output_data out;
	static_cast<Ym *>(ym)->chip.generate(&out, 1);
	*l = out.data[0];
	*r = out.data[1];
}

void ym2151_mode_write(void *ym, uint8_t data) { static_cast<Ym *>(ym)->intf.engine()->engine_mode_write(data); }
void ym2151_check_interrupts(void *ym) { static_cast<Ym *>(ym)->intf.engine()->engine_check_interrupts(); }
void ym2151_timer_expired(void *ym, unsigned tnum) { static_cast<Ym *>(ym)->intf.engine()->engine_timer_expired(tnum); }

uint32_t ym2151_save(void *ym, uint8_t *out, uint32_t max)
{
	std::vector<uint8_t> blob;
	ymfm::ymfm_saved_state st(blob, true);
	static_cast<Ym *>(ym)->chip.save_restore(st);
	uint32_t n = (uint32_t)blob.size();
	if (n > max) n = max;
	std::memcpy(out, blob.data(), n);
	return (uint32_t)blob.size();
}

void ym2151_load(void *ym, const uint8_t *in, uint32_t len)
{
	std::vector<uint8_t> blob(in, in + len);
	ymfm::ymfm_saved_state st(blob, false);
	static_cast<Ym *>(ym)->chip.save_restore(st);
}

}
