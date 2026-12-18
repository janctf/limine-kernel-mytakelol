#include <stdint.h>
#ifndef PMM_H
#define PMM_H
void init_pmm(void);
uint64_t pmm_alloc_contiguous_pages(uint64_t page_count);
void pmm_free_page(uint64_t address);
uint64_t pmm_alloc_page(void);
uint64_t pmm_get_max_addr_phys();
uint64_t pmm_get_usable_memory_bytes(void);
#endif
