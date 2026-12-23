#pragma once

// Allocator con malloc para contenedores del port que viven toda la partida.
// El operator new global sigue a JKRHeap::sCurrentHeap: un std::vector o
// std::deque estático que crece durante una sección guarda memoria de ese heap
// y queda colgando cuando la sección se destruye (crash al volver a usarlo).

#include <cstddef>
#include <cstdlib>
#include <new>

template <typename T> struct PcHostAllocator {
    using value_type = T;
    PcHostAllocator() noexcept = default;
    template <typename U> PcHostAllocator(const PcHostAllocator<U>&) noexcept {}
    T* allocate(std::size_t count)
    {
        if (count > static_cast<std::size_t>(-1) / sizeof(T)) throw std::bad_alloc();
        void* memory = std::malloc(count * sizeof(T));
        if (!memory) throw std::bad_alloc();
        return static_cast<T*>(memory);
    }
    void deallocate(T* memory, std::size_t) noexcept { std::free(memory); }
    template <typename U> bool operator==(const PcHostAllocator<U>&) const noexcept { return true; }
    template <typename U> bool operator!=(const PcHostAllocator<U>&) const noexcept { return false; }
};

// Lo mismo para memoria anidada que un allocator no alcanza (los std::string y
// std::vector de dentro de un pack): mientras vive, operator new usa malloc.
bool pc_host_alloc_active();
void pc_host_alloc_set(bool active);
struct PcHostAllocScope {
    bool prev = pc_host_alloc_active();
    PcHostAllocScope() { pc_host_alloc_set(true); }
    ~PcHostAllocScope() { pc_host_alloc_set(prev); }
};
