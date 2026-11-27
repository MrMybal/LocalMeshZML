// This file is part of meshoptimizer library; see meshoptimizer.h for version/license details
#include "meshoptimizer.h"

#include <assert.h>

// LocalMeshZML: no shared callback state between independent host threads.
static thread_local void (*gCancellationCallback)(void*) = NULL;
static thread_local void* gCancellationContext = NULL;

void meshopt_setCancellationCallback(void (*callback)(void*), void* context)
{
    gCancellationCallback = callback;
    gCancellationContext = context;
}

void meshopt_checkCancellation(void)
{
    if (gCancellationCallback)
        gCancellationCallback(gCancellationContext);
}

#ifdef MESHOPTIMIZER_ALLOC_EXPORT
meshopt_Allocator::Storage& meshopt_Allocator::storage()
{
	static Storage s = {::operator new, ::operator delete };
	return s;
}
#endif

void meshopt_setAllocator(void* (MESHOPTIMIZER_ALLOC_CALLCONV* allocate)(size_t), void (MESHOPTIMIZER_ALLOC_CALLCONV* deallocate)(void*))
{
	assert(allocate && deallocate);

	meshopt_Allocator::Storage& s = meshopt_Allocator::storage();
	s.allocate = allocate;
	s.deallocate = deallocate;
}
