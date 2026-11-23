/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __MM_P3S_MMAP_H
#define __MM_P3S_MMAP_H

#include <linux/limits.h>
#include <linux/mm.h>
#include <linux/mman.h>
#include <linux/p3s/mm.h>
#include <linux/sched.h>

#ifdef CONFIG_ARM64_PER_PROCESS_PAGE_SIZE
/*
 * File and shared mappings (including MAP_SHARED | MAP_ANONYMOUS before
 * shmem_zero_setup()) record their slice offset in vm_slice_off, so keeping
 * va % 16KB == file_offset % 16KB makes every 16KB virtual window congruent
 * with its backing folio. Any mapping with @filp decides on that alone
 * because a private /dev/zero mapping retains vm_file and stores its slice in
 * vm_slice_off, matching vma_slices_follow_address(). Private anonymous VMAs
 * derive their slice from the virtual address itself, so any 4KB-aligned hint
 * stays congruent.
 */
static inline bool p3s_mmap_needs_file_congruence(const struct file *filp,
						  unsigned long flags)
{
	return filp || (flags & MAP_SHARED);
}

static inline unsigned long p3s_mmap_align_offset(unsigned long pgoff)
{
	return (unsigned long)mm_mmap_slice_off(current->mm, pgoff) <<
	       PAGE_SHIFT_4KB;
}

/**
 * p3s_mmap_hint - Align a non-fixed mmap() address hint to file slice
 * @filp: File being mapped, or NULL for anonymous mappings
 * @addr: Page-aligned user hint address
 * @pgoff: Mapping offset in process-page units
 * @flags: mmap() flags
 *
 * In a 4KB compatibility process, round a non-congruent hint for a file or
 * shared mapping up to the next address whose offset modulo 16KB matches
 * @pgoff's slice. Leave native processes and private anonymous hints
 * unchanged.
 *
 * Return: Adjusted hint address, or @addr unchanged on overflow or when no
 * congruence adjustment is needed.
 */
static inline unsigned long p3s_mmap_hint(const struct file *filp,
					  unsigned long addr,
					  unsigned long pgoff,
					  unsigned long flags)
{
	unsigned long off, delta;

	if (!mm_is_p3s_4k(current->mm) ||
	    !p3s_mmap_needs_file_congruence(filp, flags))
		return addr;

	off = p3s_mmap_align_offset(pgoff);
	delta = (off - addr) & ~PAGE_MASK_KERNEL;
	if (delta > ULONG_MAX - addr)
		return addr;

	return addr + delta;
}

/**
 * p3s_set_mmap_align - Set host-page alignment for unmapped area search
 * @info: Pointer to struct vm_unmapped_area_info
 * @filp: File being mapped, or NULL for anonymous mappings
 * @pgoff: Mapping offset in process-page units
 * @flags: mmap() flags
 *
 * In a 4KB compatibility process, align unmapped-area searches without an
 * explicit align_mask to 16KB host page boundaries (~PAGE_MASK_KERNEL). For
 * file and shared mappings, set align_offset so the returned address starts
 * at the same 4KB slice of a 16KB page as @pgoff.
 */
static inline void p3s_set_mmap_align(struct vm_unmapped_area_info *info,
				      const struct file *filp,
				      unsigned long pgoff,
				      unsigned long flags)
{
	if (info->align_mask || !mm_is_p3s_4k(current->mm))
		return;

	info->align_mask = ~PAGE_MASK_KERNEL;
	if (p3s_mmap_needs_file_congruence(filp, flags))
		info->align_offset = p3s_mmap_align_offset(pgoff);
}

/**
 * p3s_adjust_unmapped_area_info - Align unmapped area allocations to host page
 * @info: Pointer to struct vm_unmapped_area_info
 *
 * In a 4KB compatibility process, virtual memory is backed by 16KB host
 * folios. When searching for an unmapped address range (mmap), aligning the
 * allocation to 16KB host page boundaries (~PAGE_MASK_KERNEL) ensures new
 * VMAs naturally start at a 16KB boundary unless the caller requested an
 * explicit alignment. A 16KB-aligned start gives anonymous memory slice 0,
 * avoiding partial leading folios and minimizing fragmentation.
 *
 * Because p3s_set_mmap_align() already sets align_mask and align_offset in
 * both generic_get_unmapped_area() paths, this fallback in vm_unmapped_area()
 * only matters for modules calling exported vm_unmapped_area() directly,
 * whose file mappings come out congruent only when the file offset is
 * 16KB-aligned.
 */
static inline void p3s_adjust_unmapped_area_info(struct vm_unmapped_area_info *info)
{
	if (!info->align_mask && mm_is_p3s_4k(current->mm))
		info->align_mask = ~PAGE_MASK_KERNEL;
}
#else
static inline unsigned long p3s_mmap_hint(const struct file *filp,
					  unsigned long addr,
					  unsigned long pgoff,
					  unsigned long flags)
{
	return addr;
}

static inline void p3s_set_mmap_align(struct vm_unmapped_area_info *info,
				      const struct file *filp,
				      unsigned long pgoff,
				      unsigned long flags)
{
}

static inline void p3s_adjust_unmapped_area_info(struct vm_unmapped_area_info *info)
{
}
#endif

#endif /* __MM_P3S_MMAP_H */
