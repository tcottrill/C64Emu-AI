
#include "cia_6526.h"
#include "VICII.h"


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

	timer_a = timer_a_latch = 0xFFFF;
	timer_b = timer_b_latch = 0xFFFF;
	timer_a_running = timer_b_running = false;
	timer_a_oneshot = timer_b_oneshot = false;

	cra = crb = 0;
	icr_data = icr_mask = 0;

	tod_10th = tod_sec = tod_min = 0;
	tod_hr = 1;
	tod_running = true;
	tod_latched = false;
	tod_divider = 0;

	sdr = 0;
	sdr_count = 0;
	sdr_pending = false;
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
	uint8_t out = (prb & ddrb) | (port_b_input & ~ddrb);
	return out;
}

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
		return timer_a & 0xFF;

	case TAHI:
		return (timer_a >> 8) & 0xFF;

	case TBLO:
		return timer_b & 0xFF;

	case TBHI:
		return (timer_b >> 8) & 0xFF;

	case TOD_10TH:
		tod_latched = false;  // Reading 10ths unlatches
		return tod_latched ? tod_latch[0] : tod_10th;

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
		uint8_t val = icr_data;
		icr_data = 0;  // Reading clears interrupt flags
		update_irq();
		return val;
	}

	case CRA:
		return cra;

	case CRB:
		return crb;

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
		timer_a_latch = (timer_a_latch & 0xFF00) | data;
		break;

	case TAHI:
		timer_a_latch = (timer_a_latch & 0x00FF) | (data << 8);
		// If timer is stopped, also load the counter
		if (!timer_a_running) {
			timer_a = timer_a_latch;
		}
		break;

	case TBLO:
		timer_b_latch = (timer_b_latch & 0xFF00) | data;
		break;

	case TBHI:
		timer_b_latch = (timer_b_latch & 0x00FF) | (data << 8);
		if (!timer_b_running) {
			timer_b = timer_b_latch;
		}
		break;

	case TOD_10TH:
		if (crb & 0x80) {
			alarm_10th = data & 0x0F;
		}
		else {
			tod_10th = data & 0x0F;
			tod_running = true;  // Writing 10ths starts TOD
		}
		break;

	case TOD_SEC:
		if (crb & 0x80) {
			alarm_sec = data & 0x7F;
		}
		else {
			tod_sec = data & 0x7F;
		}
		break;

	case TOD_MIN:
		if (crb & 0x80) {
			alarm_min = data & 0x7F;
		}
		else {
			tod_min = data & 0x7F;
		}
		break;

	case TOD_HR:
		if (crb & 0x80) {
			alarm_hr = data & 0x9F;
		}
		else {
			tod_hr = data & 0x9F;
			tod_running = false;  // Writing hours stops TOD
		}
		break;

	case SDR:
		sdr = data;
		sdr_pending = true;
		sdr_count = 8;
		break;

	case ICR:
		if (data & 0x80) {
			// Set bits in mask
			icr_mask |= (data & 0x1F);
		}
		else {
			// Clear bits in mask
			icr_mask &= ~(data & 0x1F);
		}
		update_irq();
		break;

	case CRA:
		cra = data & 0xEF;  // Bit 4 is strobe (force load)

		timer_a_running = (data & 0x01) != 0;
		timer_a_oneshot = (data & 0x08) != 0;
		timer_a_pb6_output = (data & 0x02) != 0;
		timer_a_toggle = (data & 0x04) != 0;

		// Force load
		if (data & 0x10) {
			timer_a = timer_a_latch;
		}
		break;

	case CRB:
		crb = data & 0xEF;

		timer_b_running = (data & 0x01) != 0;
		timer_b_oneshot = (data & 0x08) != 0;
		timer_b_pb7_output = (data & 0x02) != 0;
		timer_b_toggle = (data & 0x04) != 0;
		timer_b_count_ta = (data & 0x60) == 0x40;

		if (data & 0x10) {
			timer_b = timer_b_latch;
		}
		break;
	}
}

void CIA_6526::execute_cycle() {
	// Timer A
	if (timer_a_running) {
		bool phi2_clock = (cra & 0x20) == 0;  // Count PHI2 unless CNT mode

		if (phi2_clock) {
			if (timer_a == 0) {
				timer_a_underflow();
			}
			else {
				timer_a--;
			}
		}
	}

	// Timer B
	if (timer_b_running && !timer_b_count_ta) {
		bool phi2_clock = (crb & 0x60) == 0;  // Count PHI2

		if (phi2_clock) {
			if (timer_b == 0) {
				timer_b_underflow();
			}
			else {
				timer_b--;
			}
		}
	}

	// TOD clock is driven externally via tod_tick()
	// Called at 50Hz (PAL) or 60Hz (NTSC) from video sync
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

void CIA_6526::timer_a_underflow() {
	icr_data |= 0x01;  // Set Timer A underflow flag

	// Reload from latch
	timer_a = timer_a_latch;

	// One-shot mode stops the timer
	if (timer_a_oneshot) {
		timer_a_running = false;
		cra &= ~0x01;
	}

	// Cascade to Timer B if configured
	if (timer_b_count_ta && timer_b_running) {
		if (timer_b == 0) {
			timer_b_underflow();
		}
		else {
			timer_b--;
		}
	}

	update_irq();
}

void CIA_6526::timer_b_underflow() {
	icr_data |= 0x02;  // Set Timer B underflow flag

	timer_b = timer_b_latch;

	if (timer_b_oneshot) {
		timer_b_running = false;
		crb &= ~0x01;
	}

	update_irq();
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

	// Check alarm
	if (tod_10th == alarm_10th && tod_sec == alarm_sec &&
		tod_min == alarm_min && tod_hr == alarm_hr) {
		icr_data |= 0x04;  // Set alarm flag
		update_irq();
	}
}

void CIA_6526::update_irq() {
	bool irq_active = (icr_data & icr_mask & 0x1F) != 0;
	if (irq_active) {
		icr_data |= 0x80;  // Set IRQ occurred flag
	}

	if (irq_callback) {
		irq_callback(irq_active);
	}
}

void CIA_6526::flag_input() {
	icr_data |= 0x10;  // Set FLAG pin interrupt
	update_irq();
}
