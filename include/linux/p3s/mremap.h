/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_P3S_MREMAP_H
#define _LINUX_P3S_MREMAP_H

#include <linux/p3s/vma.h>
#include <linux/err.h>

#ifndef MREMAP_FIXED
#define MREMAP_FIXED 2
#endif

struct file;
unsigned long __get_unmapped_area(struct file *file, unsigned long addr,
				  unsigned long len, unsigned long pgoff,
				  unsigned long flags, vm_flags_t vm_flags);

/**
 * mm_mremap_fixed_keeps_slice - Check that MREMAP_FIXED keeps the slice
 * @vma: Source VMA
 * @old_addr: Source address being remapped
 * @new_addr: MREMAP_FIXED destination
 *
 * File and object mappings keep their backing offset without copying pages.
 * For anonymous mappings in a 4KB process, a same-slice move can transfer
 * the PTEs unchanged. A cross-slice MREMAP_FIXED move copies the pages to
 * new folios, which check_prep_vma() allows only when p3s_mremap_can_copy()
 * finds every page exclusively owned and unpinned. Nonfixed anonymous moves
 * retain the source slice to use the ordinary path.
 *
 * Return: True if move_page_tables() can move the PTEs unchanged.
 */
static inline bool mm_mremap_fixed_keeps_slice(const struct vm_area_struct *vma,
					       unsigned long old_addr,
					       unsigned long new_addr)
{
	return !vma_slices_follow_address(vma) || !vma_is_p3s_4k(vma) ||
	       !((old_addr ^ new_addr) & ~PAGE_MASK_KERNEL);
}

/**
 * mm_mremap_get_unmapped_area - Find an mremap() target that keeps the slice
 * @file: Backing file (if any)
 * @addr: Target address / user hint
 * @len: Length of the new mapping
 * @pgoff: Page offset in the file / mapping
 * @map_flags: MAP_* flags for get_unmapped_area
 * @old_addr: Source address being remapped
 * @mremap_flags: MREMAP_* flags (e.g. MREMAP_FIXED, MREMAP_DONTUNMAP)
 *
 * In a 4KB process, mremap() splits placement between mappings backed by
 * @file (including shared anonymous memory, which uses a shmem file) and
 * anonymous memory without a file. A mapping with @file records its slice in
 * vm_slice_off and goes directly to __get_unmapped_area(), which places
 * nonfixed moves at the slice of @pgoff as it does for mmap().
 *
 * Anonymous memory without @file has no stored slice. mremap() moves its
 * PTEs as they are, and later faults, COW, migration and sibling
 * lookaround compute the slice from the virtual address via
 * vma_slice_offset(). Its new range must therefore start at the same slice of
 * a 16KB-aligned window as @old_addr.
 *
 * Without MREMAP_FIXED, ask __get_unmapped_area() for an area of
 * @len + PAGE_SIZE_KERNEL bytes. In a 4KB process its start, res, is 16KB
 * aligned, so return res plus @old_addr's slice offset. For example, if
 * @old_addr is 0x1000 bytes into its window, it is at slice
 * (@old_addr >> PAGE_SHIFT_4KB) & P3S_SLICE_MASK = 1, and the new range
 * starts at res + (1 << PAGE_SHIFT_4KB) = res + 0x1000:
 *
 *                @old_addr                    res + 0x1000
 *                    ▼                              ▼
 *                    ┌─────────────────┐            ┌─────────────────┐
 *  ranges            │       old       │            │       new       │
 *                    └─────────────────┘            └─────────────────┘
 *              ┌─────┬─────┬─────┬─────┐      ┌─────┬─────┬─────┬─────┐
 *  4KB slices  │  0  │  1  │  2  │  3  │ ...  │  0  │  1  │  2  │  3  │
 *              └─────┴─────┴─────┴─────┘      └─────┴─────┴─────┴─────┘
 *                                             ▲
 *                                             └─ res
 *
 * A destination hint from MREMAP_DONTUNMAP (@addr) is used as is if it is
 * free and at the same slice as @old_addr. Otherwise the search starts from
 * the 16KB window that contains it.
 *
 * An MREMAP_FIXED @addr goes to __get_unmapped_area() unchanged. A
 * cross-slice private anonymous MREMAP_FIXED mapping is copied to new
 * folios by p3s_move_ptes().
 *
 * Return: Target virtual address on success, or an error value.
 */
static inline unsigned long mm_mremap_get_unmapped_area(struct file *file,
		unsigned long addr, unsigned long len, unsigned long pgoff,
		unsigned long map_flags, unsigned long old_addr,
		unsigned long mremap_flags)
{
	if (!file && mm_is_p3s_4k(current->mm)) {
		unsigned int slice =
			(old_addr >> PAGE_SHIFT_4KB) & P3S_SLICE_MASK;

		if (!(mremap_flags & MREMAP_FIXED) && (slice || addr)) {
			unsigned long res;

			/*
			 * MREMAP_DONTUNMAP treats a non-zero destination as an
			 * mmap-style hint. Use an available hint as is only if
			 * it is at the source slice. Otherwise search from the
			 * start of its 16KB window, adding padding to preserve
			 * the source slice.
			 */
			if (addr && !((old_addr ^ addr) & ~PAGE_MASK_KERNEL)) {
				res = __get_unmapped_area(file, addr, len,
							  pgoff, map_flags, 0);
				if (res == addr || IS_ERR_VALUE(res))
					return res;
			}

			res = __get_unmapped_area(file, addr & PAGE_MASK_KERNEL,
						  len + PAGE_SIZE_KERNEL,
						  pgoff, map_flags, 0);
			if (!IS_ERR_VALUE(res))
				res += (unsigned long)slice << PAGE_SHIFT_4KB;
			return res;
		}
	}

	return __get_unmapped_area(file, addr, len, pgoff, map_flags, 0);
}

#endif /* _LINUX_P3S_MREMAP_H */
