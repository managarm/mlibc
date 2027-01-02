#pragma once

#include <stdint.h>

namespace mlibc {

inline void *get_tp() {
	void *tp;
	asm volatile("mr %0, 2" : "=r"(tp));
	return tp;
}

inline uintptr_t get_sp() {
	uintptr_t sp;
	asm volatile("mr %0, 1" : "=r"(sp));
	return sp;
}

} // namespace mlibc
