#pragma once

#include <cstddef>

// A current index outside the list starts at the first (or last) file.
template<class OpenFileAt>
void openAdjacentChangedFile(std::size_t count, std::size_t current, bool previous, OpenFileAt openFileAt)
{
    if (!count) return;
    if (current >= count)
        current = previous ? 0 : count - 1;
    for (std::size_t visited = 0; visited < count; ++visited)
    {
        if (previous)
            current = current == 0 ? count - 1 : current - 1;
        else
            current = (current + 1) % count;
        if (openFileAt(current)) return;
    }
}
