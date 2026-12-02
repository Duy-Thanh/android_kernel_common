// SPDX-License-Identifier: GPL-2.0
/*
 * Default anonymous mmap placements of a 4K compat process are native-page
 * aligned while free 4K-only private anonymous hints are honored; non-fixed
 * file and shared mappings align to file_offset % 16KB and round
 * non-congruent hints up to the next congruent address, while MAP_FIXED keeps
 * explicit non-congruent addresses.
 */
#define _GNU_SOURCE

#include <fcntl.h>
#include <linux/memfd.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#include "p3s_test.h"
#include "p3s_harness.h"

#define RESERVE_SIZE	(4 * PROCESS_PAGE_SIZE)
#define ALIGNMENT_TRIALS 32

static bool default_mmaps_are_native_aligned(void)
{
	void *mappings[ALIGNMENT_TRIALS];
	unsigned int mapped = 0;
	bool passed = true;

	for (mapped = 0; mapped < ALIGNMENT_TRIALS; mapped++) {
		mappings[mapped] = mmap(NULL, PROCESS_PAGE_SIZE,
					PROT_READ | PROT_WRITE,
					MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (mappings[mapped] == MAP_FAILED) {
			passed = false;
			break;
		}
		if ((uintptr_t)mappings[mapped] & (NATIVE_PAGE_SIZE - 1))
			passed = false;
	}
	while (mapped)
		munmap(mappings[--mapped], PROCESS_PAGE_SIZE);

	return passed;
}

TEST(default_mmaps_are_native_page_aligned)
{
	EXPECT_TRUE(default_mmaps_are_native_aligned());
}

TEST(free_4k_only_hint_is_honored_and_usable)
{
	unsigned char *reservation;
	unsigned char *mapping;
	unsigned char *hint;

	reservation = mmap(NULL, RESERVE_SIZE, PROT_NONE,
			   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	ASSERT_NE(reservation, MAP_FAILED);
	hint = reservation + PROCESS_PAGE_SIZE;
	ASSERT_EQ(0, munmap(reservation, RESERVE_SIZE));
	ASSERT_NE(0UL, (uintptr_t)hint & (NATIVE_PAGE_SIZE - 1));

	mapping = mmap(hint, PROCESS_PAGE_SIZE, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	EXPECT_EQ(hint, mapping);
	if (mapping != MAP_FAILED) {
		mapping[0] = 0x5a;
		EXPECT_EQ(0x5a, FORCE_READ(mapping[0]));
		munmap(mapping, PROCESS_PAGE_SIZE);
	}
}

static void check_fd_congruence(struct __test_metadata *_metadata, int fd,
				bool check_data)
{
	static const unsigned int slice_steps[] = { 0, 1, 2, 3, 5, 11 };
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(slice_steps); i++) {
		off_t off = (off_t)slice_steps[i] * PROCESS_PAGE_SIZE;
		size_t expect_mod = (size_t)off & (NATIVE_PAGE_SIZE - 1);
		unsigned int mode;

		for (mode = 0; mode < 2; mode++) {
			int flags = mode ? MAP_SHARED : MAP_PRIVATE;
			unsigned char *m;

			m = mmap(NULL, 2 * PROCESS_PAGE_SIZE,
				 PROT_READ | PROT_WRITE, flags, fd, off);
			ASSERT_NE(m, MAP_FAILED);
			EXPECT_EQ(expect_mod,
				  (uintptr_t)m & (NATIVE_PAGE_SIZE - 1));
			if (check_data) {
				EXPECT_EQ((unsigned long)off,
					  p3s_maps_offset(m));
				EXPECT_EQ((unsigned char)(0x20 + slice_steps[i]),
					  m[0]);
				EXPECT_EQ((unsigned char)(0x21 + slice_steps[i]),
					  m[PROCESS_PAGE_SIZE]);
			}
			munmap(m, 2 * PROCESS_PAGE_SIZE);
		}
	}
}

TEST(file_and_shmem_offsets_select_congruent_addresses)
{
	char tmpl[] = "./mmap-congruent-XXXXXX";
	size_t file_len = 16 * PROCESS_PAGE_SIZE;
	unsigned char page[PROCESS_PAGE_SIZE];
	int memfd, diskfd, zerofd;
	unsigned int s;

	memfd = memfd_create("mmap-congruent", MFD_CLOEXEC);
	ASSERT_GE(memfd, 0);
	ASSERT_EQ(0, ftruncate(memfd, file_len));

	diskfd = mkstemp(tmpl);
	ASSERT_GE(diskfd, 0);
	unlink(tmpl);
	ASSERT_EQ(0, ftruncate(diskfd, file_len));

	for (s = 0; s < 16; s++) {
		memset(page, 0x20 + s, sizeof(page));
		ASSERT_EQ((ssize_t)sizeof(page),
			  pwrite(memfd, page, sizeof(page),
				 (off_t)s * PROCESS_PAGE_SIZE));
		ASSERT_EQ((ssize_t)sizeof(page),
			  pwrite(diskfd, page, sizeof(page),
				 (off_t)s * PROCESS_PAGE_SIZE));
	}

	check_fd_congruence(_metadata, memfd, true);
	check_fd_congruence(_metadata, diskfd, true);

	zerofd = open("/dev/zero", O_RDWR | O_CLOEXEC);
	ASSERT_GE(zerofd, 0);
	check_fd_congruence(_metadata, zerofd, false);

	close(zerofd);
	close(diskfd);
	close(memfd);
}

TEST(non_congruent_file_hints_round_up)
{
	unsigned char *res = NULL, *base, *m, *guard;
	unsigned char *hint, *expected;
	unsigned int hint_s, off_s;
	int memfd;

	memfd = memfd_create("mmap-hints", MFD_CLOEXEC);
	ASSERT_GE(memfd, 0);
	ASSERT_EQ(0, ftruncate(memfd, 8 * NATIVE_PAGE_SIZE));

	base = map_aligned_prot(2 * NATIVE_PAGE_SIZE, PROT_NONE, &res);
	ASSERT_NE(base, MAP_FAILED);
	ASSERT_EQ(0, munmap(base, 2 * NATIVE_PAGE_SIZE));

	for (off_s = 0; off_s < P3S_SLICES; off_s++) {
		off_t off = (off_t)off_s * PROCESS_PAGE_SIZE;

		for (hint_s = 0; hint_s < P3S_SLICES; hint_s++) {
			unsigned int mode;

			hint = base + hint_s * PROCESS_PAGE_SIZE;
			expected = hint +
				(((off_s * PROCESS_PAGE_SIZE) -
				  (uintptr_t)hint) & (NATIVE_PAGE_SIZE - 1));

			for (mode = 0; mode < 2; mode++) {
				int flags = mode ? MAP_SHARED : MAP_PRIVATE;

				m = mmap(hint, PROCESS_PAGE_SIZE,
					 PROT_READ | PROT_WRITE,
					 flags, memfd, off);
				ASSERT_NE(m, MAP_FAILED);
				EXPECT_EQ((size_t)off,
					  (uintptr_t)m & (NATIVE_PAGE_SIZE - 1));
				EXPECT_EQ(expected, m);
				munmap(m, PROCESS_PAGE_SIZE);
			}
		}
	}

	/*
	 * When the rounded-up congruent slot is occupied, the fallback search
	 * still places the mapping at an address congruent with @off.
	 */
	hint = base + 2 * PROCESS_PAGE_SIZE;
	expected = base + NATIVE_PAGE_SIZE + PROCESS_PAGE_SIZE;
	guard = mmap(expected, PROCESS_PAGE_SIZE, PROT_NONE,
		     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	ASSERT_EQ(expected, guard);
	m = mmap(hint, PROCESS_PAGE_SIZE, PROT_READ | PROT_WRITE,
		 MAP_SHARED, memfd, PROCESS_PAGE_SIZE);
	ASSERT_NE(m, MAP_FAILED);
	EXPECT_NE(hint, m);
	EXPECT_NE(expected, m);
	EXPECT_EQ((size_t)PROCESS_PAGE_SIZE,
		  (uintptr_t)m & (NATIVE_PAGE_SIZE - 1));
	munmap(m, PROCESS_PAGE_SIZE);
	munmap(guard, PROCESS_PAGE_SIZE);

	munmap(res, 3 * NATIVE_PAGE_SIZE);
	close(memfd);
}

TEST(shared_anon_hint_rounds_up_to_native_page)
{
	unsigned char *res = NULL, *base, *m;

	base = map_aligned_prot(2 * NATIVE_PAGE_SIZE, PROT_NONE, &res);
	ASSERT_NE(base, MAP_FAILED);
	ASSERT_EQ(0, munmap(base, 2 * NATIVE_PAGE_SIZE));

	m = mmap(base + PROCESS_PAGE_SIZE, PROCESS_PAGE_SIZE,
		 PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	ASSERT_NE(m, MAP_FAILED);
	EXPECT_EQ(base + NATIVE_PAGE_SIZE, m);
	EXPECT_EQ(0UL, (uintptr_t)m & (NATIVE_PAGE_SIZE - 1));
	munmap(m, PROCESS_PAGE_SIZE);
	munmap(res, 3 * NATIVE_PAGE_SIZE);
}

TEST(map_fixed_keeps_non_congruent_address)
{
	unsigned char *res = NULL, *base, *m;
	int memfd;

	memfd = memfd_create("mmap-fixed", MFD_CLOEXEC);
	ASSERT_GE(memfd, 0);
	ASSERT_EQ(0, ftruncate(memfd, NATIVE_PAGE_SIZE));

	base = map_aligned_prot(NATIVE_PAGE_SIZE, PROT_NONE, &res);
	ASSERT_NE(base, MAP_FAILED);
	ASSERT_EQ(0, munmap(base, NATIVE_PAGE_SIZE));

	m = mmap(base, PROCESS_PAGE_SIZE, PROT_READ | PROT_WRITE,
		 MAP_SHARED | MAP_FIXED, memfd, PROCESS_PAGE_SIZE);
	ASSERT_EQ(base, m);
	munmap(m, PROCESS_PAGE_SIZE);

	m = mmap(base, PROCESS_PAGE_SIZE, PROT_READ | PROT_WRITE,
		 MAP_SHARED | MAP_FIXED_NOREPLACE, memfd, 2 * PROCESS_PAGE_SIZE);
	ASSERT_EQ(base, m);
	munmap(m, PROCESS_PAGE_SIZE);

	munmap(res, 2 * NATIVE_PAGE_SIZE);
	close(memfd);
}

P3S_HARNESS_4KB_MAIN
