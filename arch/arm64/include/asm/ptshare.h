/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2026 Google LLC
 */
#ifndef __ASM_PTSHARE_H
#define __ASM_PTSHARE_H

#include <linux/align.h>
#include <linux/minmax.h>
#include <asm/tlbflush.h>

/**
 * __flush_tlb_page_all_asids_nosync - Flush one TTBR0 page across all ASIDs
 * @uaddr: User (TTBR0) virtual address to invalidate.
 *
 * vaale1is matches all ASIDs, so one instruction covers both kernel and user
 * ASIDs under KPTI while leaving TTBR1 untouched. Caller must issue the
 * trailing completion barrier.
 */
static inline void __flush_tlb_page_all_asids_nosync(unsigned long uaddr)
{
	unsigned long addr;

	dsb(ishst);
	addr = __TLBI_VADDR(uaddr, 0);
	__tlbi(vaale1is, addr);
}

/**
 * __flush_tlb_range_all_asids_nosync - Flush a TTBR0 range across all ASIDs
 * @start: Start of the user virtual-address range.
 * @end: End of the user virtual-address range.
 * @stride: Granularity of invalidations, as in __flush_tlb_range_nosync().
 * @last_level: True to invalidate only leaf entries.
 * @tlb_level: Page-table level hint, or TLBI_TTL_UNKNOWN.
 *
 * Rounds [@start, @end) outward to @stride boundaries. Caller must issue the
 * trailing completion barrier whenever this returns true.
 *
 * Return: true if invalidated (or empty range), false without invalidating
 * when FEAT_TLBIRANGE is unavailable and the rounded range reaches
 * MAX_DVM_OPS strides.
 */
static inline bool __flush_tlb_range_all_asids_nosync(unsigned long start,
						      unsigned long end,
						      unsigned long stride,
						      bool last_level,
						      int tlb_level)
{
	unsigned long pages;

	if (start >= end)
		return true;

	start = round_down(start, stride);
	end = round_up(end, stride);
	pages = (end - start) >> PAGE_SHIFT;

	if (!system_supports_tlb_range()) {
		if ((end - start) >= (MAX_DVM_OPS * stride))
			return false;

		dsb(ishst);
		if (last_level)
			__flush_tlb_range_op(vaale1is, start, pages, stride, 0,
					     tlb_level, false, false);
		else
			__flush_tlb_range_op(vaae1is, start, pages, stride, 0,
					     tlb_level, false, false);

		return true;
	}

	dsb(ishst);
	while (pages > 0) {
		unsigned long chunk = min(pages, MAX_TLBI_RANGE_PAGES);

		if (last_level)
			__flush_tlb_range_op(vaale1is, start, chunk, stride, 0,
					     tlb_level, false, lpa2_is_enabled());
		else
			__flush_tlb_range_op(vaae1is, start, chunk, stride, 0,
					     tlb_level, false, lpa2_is_enabled());

		start += chunk << PAGE_SHIFT;
		pages -= chunk;
	}

	return true;
}

#endif /* __ASM_PTSHARE_H */
