//Firstly I want to start off by saying that I will commit a great sin by writing this code
//It is a very bad idea I had as a joke
//I dont even know what to say
//Whoever maintains this in the future, forgive me for the atrocious crime I have committed towards this codebase
//May a better allocator be written
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "mm/valloc/valloc.h"

///Allocates bytes/4096 rounded up to the nearest one, disgusting, i know
///@param bytes The amount of bytes to allocate
///@returns a pointer to the start of the allocated memory
///Dont depend on the internal semantics of it allocating extra memory, ill get rid of that later -December 3rd, 2026
void* kmalloc(size_t bytes){
	if(bytes == 0) return 0;
	size_t pages = (bytes / 4096) + (bytes % 4096 != 0);
	uint64_t allocated_virt = (uint64_t)valloc(pages); //Im genuinely crying while writing this
	if(allocated_virt == 0)
		return 0;
	for(size_t i = 0; i < pages; i++){
		uint64_t phys = pmm_alloc_page();
		if(phys == 0){
			for(size_t j = 0; j < i; j++){
				pmm_free_page(vmm_get_phys(allocated_virt+(j*4096),0));
				vmm_unmap(allocated_virt+(j*4096),0); //Lowkey unsafe if freeing is interrupted, but safety is a construct, which I dont partake in
			}
			vfree((void*)allocated_virt);
			return 0;
		}
		vmm_map(allocated_virt + (i * 4096),phys,0);
	}
	return (void*)allocated_virt;

}


void kfree(void* ptr){
	if(ptr == NULL || ptr == 0){
		return;
	}
	uint64_t virt_pointer = (uint64_t)ptr;
	uint64_t page_length = vfree(ptr) / 4096; //No need to do any wacky rounding here, since the virtual allocator already allocates in pages internally

	for(size_t i = 0; i < page_length; i++){
		pmm_free_page(vmm_get_phys(virt_pointer+(i*4096),0));
		vmm_unmap(virt_pointer+(i*4096),0);
	}

}
