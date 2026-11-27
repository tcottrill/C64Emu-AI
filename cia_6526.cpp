#include "cia_6526.h"
#include "VICII.h"


// =============================================================================
// Timer (Lorenz model, VICE ciatimer.c)
// =============================================================================

// The state transition of one system clock: the CR bits are kept, everything
// else is derived (2-cycle delays for start, force load and one-shot).
uint16_t CIA_6526::next_state(uint16_t i) {
	uint16_t t = i & (T_CR_START | T_CR_ONESHOT | T_PHI2IN);
	if ((i & T_CR_START) && (i & T_PHI2IN)) t |= T_COUNT2;
	if ((i & T_COUNT2) || ((i & T_STEP) && (i & T_CR_START))) t |= T_COUNT3;
	if (i & T_COUNT3) t |= T_COUNT;
	if (i & T_CR_FLOAD) t |= T_LOAD1;
	if (i & T_LOAD1) t |= T_LOAD;
	if (i & T_CR_ONESHOT) t |= T_ONESHOT0;
	if (i & T_ONESHOT0) t |= T_ONESHOT;
	return t;
}

void CIA_6526::Timer::step() {
	if (cnt && (state & T_COUNT3)) cnt--;
	state = next_state(state);
	underflow = false;
	if (cnt == 0 && (state & T_COUNT3)) {
		state |= T_LOAD | T_OUT;
		underflow = true;
	}
	if (state & T_LOAD) {
		cnt = latch;
		state &= ~T_COUNT3;
	}
	if ((state & T_OUT) && (state & (T_ONESHOT | T_ONESHOT0))) {
		state &= ~(T_CR_START | T_COUNT2);
	}
}

// bit 0 start, 3 one-shot, 4 force load, 5 = 0: count phi2, 1: count CNT/steps
void CIA_6526::Timer::set_ctrl(uint8_t cr) {
	state &= ~T_CR_MASK;
	state |= (cr & T_CR_MASK) ^ T_PHI2IN;
}

void CIA_6526::Timer::set_latch_lo(uint8_t v) {
	latch = (latch & 0xFF00) | v;
	if (state & T_LOAD) cnt = (cnt & 0xFF00) | v;
}

void CIA_6526::Timer::set_latch_hi(uint8_t v) {
	latch = (latch & 0x00FF) | (uint16_t)(v << 8);
	if ((state & T_LOAD) || !(state & T_CR_START)) cnt = latch;
}

// =============================================================================
// CIA 6526 Implementation
// =============================================================================

CIA_6526::CIA_6526() {
	reset();
}

void CIA_6526::reset() {
	pra = 0xFF;
	prb = 0xFF;
	ddra = 0;
	ddrb = 0;

	ta = Timer();
	tb = Timer();
	cra = crb = 0;

	icr_mask = 0;
	irqflags = new_irqflags = ack_irqflags = 0;
	ifr_delay = 0;
	irq_line = false;
	icr_read_last_cycle = false;
	tb_bug = false;

	tod_10th = tod_sec = tod_min = 0;
	tod_hr = 1;
	// The clock is stopped after reset until the tenths register is written,
	// and the alarm is cleared (VICE ciacore reset: todstopped, todalarm).
	tod_running = false;
	tod_latched = false;
	tod_divider = 0;
	alarm_10th = alarm_sec = alarm_min = alarm_hr = 0;

	sdr = 0;
	tx_shift = tx_buffer = rx_shift = 0;
	tx_edges = rx_bits = rx_edges = 0;
	tx_buffered = false;
	tx_load_pipe = tx_clock_pipe = serial_irq_pipe = 0;
	rx_sample_delay = 0;
	// Release the pins first: a rising CNT must not leave a count pending
	// across the reset.
	serial_pins(true, true);
	cnt_rise_pending = ta_underflow_previous = serial_force_finish = false;
	cnt_history = 0x0f;
	set_int(false);
}

void CIA_6526::set_port_a_input(uint8_t value) {
	port_a_input = value;
}

void CIA_6526::set_port_b_input(uint8_t value) {
	port_b_input = value;
}

uint8_t CIA_6526::get_port_a_output() {
	// Output bits come from PRA, input bits come from external
	return (pra & ddra) | (port_a_input & ~ddra);
}

uint8_t CIA_6526::get_port_b_output() {
	return apply_pb_timer_outputs((prb & ddrb) | (port_b_input & ~ddrb));
}

// Timer outputs override PB6/PB7 when enabled: toggle flip-flop, or a
// one-cycle pulse in the underflow cycle.
uint8_t CIA_6526::apply_pb_timer_outputs(uint8_t out) const {
	if (cra & 0x02) {
		out &= 0xBF;
		if ((cra & 0x04) ? ta.toggle : (ta.state & T_OUT) != 0) out |= 0x40;
	}
	if (crb & 0x02) {
		out &= 0x7F;
		if ((crb & 0x04) ? tb.toggle : (tb.state & T_OUT) != 0) out |= 0x80;
	}
	return out;
}

// -----------------------------------------------------------------------------
// Interrupt pipeline
// -----------------------------------------------------------------------------

void CIA_6526::set_int(bool on) {
	irq_line = on;
	if (irq_callback) irq_callback(on);
}

void CIA_6526::set_irq_flag(uint8_t bits) {
	irqflags |= bits;
	new_irqflags |= bits;
	ack_irqflags &= ~bits;
}

// Once per cycle, after the timers stepped (VICE cia_run_ifr_cycle).
void CIA_6526::run_ifr_cycle() {
	uint32_t delay = ifr_delay;

	if (delay & IRQ_ACK0) {
		irqflags &= ~ack_irqflags;
		if (!new_model) irqflags &= ~IM_SET;
		ack_irqflags = 0;
	}

	if (new_irqflags & icr_mask & 0x1F) {
		if (new_model && !icr_read_last_cycle) delay |= IRQ_RAISE0 | IRQ_D7SET0;
		else                                    delay |= IRQ_RAISE1 | IRQ_D7SET1;
	}

	if (delay & IRQ_D7SET0) irqflags |= IM_SET;
	if (delay & IRQ_RAISE0) set_int(true);

	new_irqflags = 0;
	delay <<= 1;
	delay &= ~IRQ_CLEAR;
	ifr_delay = delay;
}

// -----------------------------------------------------------------------------
// Register access
// -----------------------------------------------------------------------------

uint8_t CIA_6526::read(uint8_t reg) {
	reg &= 0x0F;

	switch (reg) {
	case PRA:
		return get_port_a_output();

	case PRB:
		return get_port_b_output();

	case DDRA:
		return ddra;

	case DDRB:
		return ddrb;

	case TALO:
		return ta.cnt & 0xFF;

	case TAHI:
		return (ta.cnt >> 8) & 0xFF;

	case TBLO:
		return tb.cnt & 0xFF;

	case TBHI:
		return (tb.cnt >> 8) & 0xFF;

	case TOD_10TH:
	{
		const uint8_t value = tod_latched ? tod_latch[0] : tod_10th;
		tod_latched = false;  // Release the snapshot AFTER returning its last digit.
		return value;
	}

	case TOD_SEC:
		return tod_latched ? tod_latch[1] : tod_sec;

	case TOD_MIN:
		return tod_latched ? tod_latch[2] : tod_min;

	case TOD_HR:
		// Reading hours latches the TOD
		if (!tod_latched) {
			tod_latch[0] = tod_10th;
			tod_latch[1] = tod_sec;
			tod_latch[2] = tod_min;
			tod_latch[3] = tod_hr;
			tod_latched = true;
		}
		return tod_latched ? tod_latch[3] : tod_hr;

	case SDR:
		return sdr;

	case ICR:
	{
		// VICE cia_read_ ICR. The flags are cleared one cycle after the read
		// (ACK1 -> ACK0); on the old CIA the register itself reads clear at once.
		uint8_t result;
		icr_read_last_cycle = true;
		if (tb_bug) {
			// 6526: a timer B underflow in the cycle after an ICR read is lost
			irqflags &= ~IM_TB;
			tb_bug = false;
		}
		if (new_model) {
			if ((ifr_delay & IRQ_RAISE0) && (irqflags & 0x1F)) irqflags |= IM_SET;
			if (irqflags & 0x9F) ack_irqflags |= (irqflags & 0x9F) | 0x80;
			ifr_delay |= IRQ_ACK1;
			ifr_delay &= ~(IRQ_RAISE0 | IRQ_D7SET0);
			result = irqflags;
		}
		else {
			ifr_delay |= IRQ_ACK1;
			ifr_delay &= ~IRQ_RAISE0;
			result = irqflags;
			irqflags &= IM_SET;
			new_irqflags = 0;
		}
		ifr_delay |= IRQ_READ0;
		set_int(false);
		return result;
	}

	case CRA:
		return (cra & ~0x01) | (ta.running() ? 0x01 : 0);

	case CRB:
		return (crb & ~0x01) | (tb.running() ? 0x01 : 0);

	default:
		return 0xFF;
	}
}

void CIA_6526::write(uint8_t reg, uint8_t data) {
	reg &= 0x0F;

	switch (reg) {
	case PRA:
		pra = data;
		if (port_a_callback) {
			port_a_callback(get_port_a_output(), ddra);
		}
		break;

	case PRB:
		prb = data;
		if (port_b_callback) {
			port_b_callback(get_port_b_output(), ddrb);
		}
		break;

	case DDRA:
		ddra = data;
		if (port_a_callback) {
			port_a_callback(get_port_a_output(), ddra);
		}
		break;

	case DDRB:
		ddrb = data;
		if (port_b_callback) {
			port_b_callback(get_port_b_output(), ddrb);
		}
		break;

	case TALO:
		ta.set_latch_lo(data);
		break;

	case TAHI:
		ta.set_latch_hi(data);
		break;

	case TBLO:
		tb.set_latch_lo(data);
		break;

	case TBHI:
		tb.set_latch_hi(data);
		break;

	case TOD_10TH:
		if (crb & 0x80) {
			alarm_10th = data & 0x0F;
		}
		else {
			tod_10th = data & 0x0F;
			// Writing 10ths starts TOD. A restart begins a full tenth: the
			// input divider does not keep counts from before the stop.
			if (!tod_running) tod_divider = 0;
			tod_running = true;
		}
		check_tod_alarm();
		break;

	case TOD_SEC:
		if (crb & 0x80) {
			alarm_sec = data & 0x7F;
		}
		else {
			tod_sec = data & 0x7F;
		}
		check_tod_alarm();
		break;

	case TOD_MIN:
		if (crb & 0x80) {
			alarm_min = data & 0x7F;
		}
		else {
			tod_min = data & 0x7F;
		}
		check_tod_alarm();
		break;

	case TOD_HR:
		if (crb & 0x80) {
			alarm_hr = data & 0x9F;
		}
		else {
			// Writing hour 12 to the clock (not the alarm) flips AM/PM: the
			// chip stores the opposite flag (VICE ciacore_store TOD_HR).
			uint8_t hr = data & 0x9F;
			if ((hr & 0x1F) == 0x12) hr ^= 0x80;
			tod_hr = hr;
			tod_running = false;  // Writing hours stops TOD
		}
		check_tod_alarm();
		break;

	case SDR:
		sdr = data;
		if (cra & 0x40) tx_load_pipe |= 2; // CPU write -> shifter, two clocks
		break;

	case ICR:
		// VICE ciacore_store ICR
		if (data & 0x80) icr_mask |= (data & 0x7F);
		else             icr_mask &= ~(data & 0x7F);

		if ((irqflags & icr_mask & 0x7F) != 0) {
			// Pending or active interrupts are never cancelled by this.
			if (!irq_line) {
				if (new_model) {
					if (!(ifr_delay & IRQ_READ1)) ifr_delay |= IRQ_RAISE0 | IRQ_D7SET0;
				}
				else {
					ifr_delay |= IRQ_RAISE1 | IRQ_D7SET1;
				}
			}
		}
		else if (!new_model) {
			if (ifr_delay & IRQ_ACK_1) ifr_delay &= ~(IRQ_RAISE0 | IRQ_D7SET0);
		}
		break;

	case CRA:
		if ((data ^ cra) & 0x40) {
			serial_direction_change((data & 0x40) != 0);
		}
		if ((data & 0x01) && !(cra & 0x01)) ta.toggle = true;   // start sets the toggle line
		ta.set_ctrl(data);
		cra = data & 0xEF;  // Bit 4 is strobe (force load)
		break;

	case CRB:
		if ((data & 0x01) && !(crb & 0x01)) tb.toggle = true;
		// Bit 6 set: count timer A underflows (with or without CNT, which is
		// high on the C64) - fed as single steps, never as phi2.
		tb.set_ctrl((data & 0x40) ? (uint8_t)(data | 0x20) : data);
		crb = data & 0xEF;
		break;
	}
}

// =============================================================================
// Per-cycle update, before the CPU's access of the same cycle
// =============================================================================

void CIA_6526::execute_cycle() {
	// The ICR-read marker refers to the previous cycle's access.
	const bool read_prev = icr_read_last_cycle;
	icr_read_last_cycle = false;
	// CNT edges use the same timer pipeline as the existing TA->TB cascade.
	if (cnt_rise_pending) {
		if (cra & 0x20) ta.state |= T_STEP;
		if ((crb & 0x60) == 0x20) tb.state |= T_STEP;
		cnt_rise_pending = false;
	}

	ta.step();
	if (ta.underflow) {
		set_irq_flag(IM_TA);
		ta.toggle = !ta.toggle;
	}

	tb.step();
	// Cascade: a timer A underflow is one pulse into timer B's step input,
	// seen by B's state machine from the next cycle on (VICE: cia_do_step_tb
	// runs after timer B was brought up to the underflow cycle).
	if (ta.underflow && (crb & 0x40) && tb.running() &&
		(!(crb & 0x20) || (cnt_input && cnt_output))) tb.state |= T_STEP;
	if (tb.underflow) {
		set_irq_flag(IM_TB);
		tb.toggle = !tb.toggle;
		// 6526 timer B bug: an underflow right after an ICR read is dropped
		// from the next read.
		tb_bug = (!new_model && read_prev);
	}
	else if (!tb.underflow && read_prev) {
		tb_bug = false;
	}

	// Timer outputs on PB6/PB7 change with the timers
	if ((cra | crb) & 0x02) {
		if (port_b_callback) port_b_callback(get_port_b_output(), ddrb);
	}

	serial_cycle();

	// Hold the read marker for the ICR read that happens in THIS cycle's CPU
	// access: run_ifr_cycle for the new model looks at the previous cycle.
	{
		const bool save = icr_read_last_cycle;
		icr_read_last_cycle = read_prev;
		run_ifr_cycle();
		icr_read_last_cycle = save;
	}
}

// Serial timing uses the same before-CPU-access clock boundary as the timers.
// MOS 6526: MSB first, two CNT edges per bit, one-byte transmit buffer.
// Internal delays are expressed as clock pipelines, not byte completion guesses.
void CIA_6526::serial_pins(bool sp, bool cnt) {
	if (sp == sp_output && cnt == cnt_output) return;
	bool rise = !cnt_output && cnt && cnt_input;
	sp_output = sp; cnt_output = cnt;
	if (rise) cnt_rise_pending = true;
	if (serial_output_callback) serial_output_callback(sp, cnt);
}

void CIA_6526::set_cnt_input(bool high) {
	if (cnt_input == high) return;
	bool rise = !cnt_input && high && cnt_output;
	cnt_input = high;
	if (!(cra & 0x40) && cnt_output) {
		if (!high && !rx_edges) rx_edges = 16;
		if (rx_edges) --rx_edges;
	}
	if (rise) {
		cnt_rise_pending = true;
		if (!(cra & 0x40)) rx_sample_delay = 2;
	}
}

void CIA_6526::serial_direction_change(bool output) {
	// A direction switch abandons the byte in progress without an SDR flag.
	// The one exception is the 6526 quirk below (VICE strange_extra_sdr_flags,
	// VICE bug 1219): leaving output mode at certain CNT phases arms a flag
	// that is raised when the port is switched back to output.
	if (!output) {
		// The old 6526 also looks at the current CNT level (bit 0); the
		// 6526A only at the two before it (VICE strange_extra_sdr_flags).
		const uint8_t cnt_high = new_model ? 6 : 7;
		serial_force_finish = (cnt_history & cnt_high) != cnt_high ||
			(tx_edges != 2 && (tx_clock_pipe & 1) && !(tx_clock_pipe & 2));
	} else if (serial_force_finish) {
		serial_irq_pipe |= 2;
		serial_force_finish = false;
	}
	tx_edges = rx_bits = rx_edges = 0;
	tx_buffered = false;
	tx_load_pipe = tx_clock_pipe = 0;
	rx_sample_delay = 0;
	serial_pins(true, true);
}

void CIA_6526::serial_cycle() {
	const bool clock_edge = (tx_clock_pipe & 1) != 0;
	const bool load = (tx_load_pipe & 1) != 0;
	const bool irq = (serial_irq_pipe & 1) != 0;
	tx_clock_pipe >>= 1; tx_load_pipe >>= 1; serial_irq_pipe >>= 1;
	if (irq) set_irq_flag(IM_SDR);

	if (cra & 0x40) {
		// Suppress repeated zero-latch underflows without an intervening low
		// timer-output cycle; otherwise CNT would exceed the chip's max rate.
		// CNT toggles in the cycle after the underflow (VICE ciacore_intta:
		// TOGGLE_CNT1 is scheduled in the underflow cycle and acts one later).
		if (ta.underflow && !ta_underflow_previous && tx_edges) tx_clock_pipe |= 1;
		if (load) {
			if (!tx_edges) { tx_shift = sdr; tx_edges = 16; }
			else { tx_buffer = sdr; tx_buffered = true; }
		}
		if (clock_edge && tx_edges) {
			--tx_edges;
			if (tx_edges & 1) {
				serial_pins((tx_shift & 0x80) != 0, false);
				if (tx_edges == 1) serial_irq_pipe |= 2;
			} else {
				serial_pins(sp_output, true);
				tx_shift <<= 1;
				if (!tx_edges && tx_buffered) {
					tx_shift = tx_buffer; tx_edges = 16; tx_buffered = false;
				}
			}
		}
	} else if (rx_sample_delay && --rx_sample_delay == 0) {
		rx_shift = (uint8_t)((rx_shift << 1) | (sp_input ? 1 : 0));
		if (++rx_bits == 8) {
			sdr = rx_shift; rx_bits = 0;
			set_irq_flag(IM_SDR);
		}
	}
	ta_underflow_previous = ta.underflow;
	cnt_history = (uint8_t)(((cnt_history << 1) | (cnt_output ? 1 : 0)) & 15);
}

// =============================================================================
// TOD Clock Input - Call once per video frame (50Hz PAL / 60Hz NTSC)
// =============================================================================
void CIA_6526::tod_tick() {
	if (!tod_running) return;

	tod_divider++;

	// CRA bit 7 selects the expected input frequency:
	//   Bit 7 = 0: Expects 60Hz, divide by 6 to get 10Hz
	//   Bit 7 = 1: Expects 50Hz, divide by 5 to get 10Hz
	//
	// Note: If there's a mismatch between actual input frequency and
	// CRA setting, the TOD will run fast or slow (authentic behavior).
	int divisor = (cra & 0x80) ? 5 : 6;

	if (tod_divider >= divisor) {
		tod_divider = 0;
		increment_tod();
	}
}

void CIA_6526::increment_tod() {
	// BCD increment
	tod_10th++;
	if (tod_10th > 9) {
		tod_10th = 0;

		// Increment seconds (BCD)
		uint8_t sec_lo = (tod_sec & 0x0F) + 1;
		uint8_t sec_hi = (tod_sec >> 4) & 0x07;

		if (sec_lo > 9) {
			sec_lo = 0;
			sec_hi++;
		}
		if (sec_hi > 5) {
			sec_hi = 0;

			// Increment minutes
			uint8_t min_lo = (tod_min & 0x0F) + 1;
			uint8_t min_hi = (tod_min >> 4) & 0x07;

			if (min_lo > 9) {
				min_lo = 0;
				min_hi++;
			}
			if (min_hi > 5) {
				min_hi = 0;

				// Increment hours (12-hour format with AM/PM)
				bool pm = (tod_hr & 0x80) != 0;
				uint8_t hr = tod_hr & 0x1F;
				uint8_t hr_lo = hr & 0x0F;
				uint8_t hr_hi = (hr >> 4) & 0x01;

				hr_lo++;
				if (hr_lo > 9) {
					hr_lo = 0;
					hr_hi++;
				}

				hr = (hr_hi << 4) | hr_lo;

				if (hr == 0x12) {
					pm = !pm;  // Toggle AM/PM at noon/midnight
				}
				else if (hr == 0x13) {
					hr = 0x01;  // Wrap from 12 to 1
				}

				tod_hr = hr | (pm ? 0x80 : 0);
			}
			tod_min = (min_hi << 4) | min_lo;
		}
		tod_sec = (sec_hi << 4) | sec_lo;
	}

	check_tod_alarm();
}

// The alarm comparator runs whenever the clock or the alarm changes: on a
// tick and on a register write (VICE check_ciatodalarm).
void CIA_6526::check_tod_alarm() {
	if (tod_10th == alarm_10th && tod_sec == alarm_sec &&
		tod_min == alarm_min && tod_hr == alarm_hr) {
		set_irq_flag(IM_TOD);
	}
}

void CIA_6526::flag_input() {
	set_irq_flag(IM_FLAG);
}
