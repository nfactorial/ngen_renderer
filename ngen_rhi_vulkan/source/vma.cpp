// Spec: rhi-vulkan-context. Behaviour changes go through it.
// VMA's implementation, compiled once. Vulkan functions come from the linked loader.
// VMA is told the Vulkan 1.1 the allocator is created with, so it imports no 1.3 function; Android's libvulkan
// exports only what its API level has, and links no 1.3 entry point at minSdk 29.
#define VMA_VULKAN_VERSION 1001000
#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 1
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#include <vk_mem_alloc.h>
