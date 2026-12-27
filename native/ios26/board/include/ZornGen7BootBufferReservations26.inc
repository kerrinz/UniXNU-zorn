bool GmuDynamicReservations::valid(const VmaState &vma) const
{
    const uint64_t end = uint64_t(vma.actual_start) + vma.actual_bytes;
    const auto base = reinterpret_cast<uintptr_t>(actual_intervals);
    if (!vma.actual_bytes || end > (uint64_t(1) << 32) || actual_count > actual_capacity ||
        (actual_capacity && (!base || base % alignof(GmuVaInterval) ||
            actual_capacity > SIZE_MAX / sizeof(GmuVaInterval) ||
            base > UINTPTR_MAX - (actual_capacity * sizeof(GmuVaInterval) - 1))))
        return false;

    uint64_t previous_end = vma.actual_start;
    for (size_t i = 0; i < actual_count; ++i) {
        const auto &used = actual_intervals[i];
        const uint64_t used_end = uint64_t(used.actual_start) + used.actual_bytes;
        if (!used.actual_bytes || used.actual_start < previous_end || used_end > end)
            return false;
        previous_end = used_end;
    }
    return true;
}

GmuDynamicReservations::Position GmuDynamicReservations::firstHole(
    const VmaState &vma, uint32_t bytes, uint32_t alignment) const
{
    if (!alignment || (alignment & (alignment - 1u)))
        return {};
    const uint64_t mask = alignment - 1u;
    uint64_t candidate = (vma.actual_start + mask) & ~mask;
    size_t at = 0;
    for (; at < actual_count; ++at) {
        const auto &used = actual_intervals[at];
        if (candidate + bytes <= used.actual_start)
            break;
        candidate = (uint64_t(used.actual_start) + used.actual_bytes + mask) & ~mask;
    }
    const uint64_t limit = uint64_t(vma.actual_start) + vma.actual_bytes;
    if (candidate > UINT32_MAX || candidate + bytes > limit)
        return {};
    return {uint32_t(candidate), at};
}

size_t GmuDynamicReservations::fixedInsertion(uint32_t address, uint32_t bytes) const
{
    const uint64_t end = uint64_t(address) + bytes;
    for (size_t i = 0; i < actual_count; ++i) {
        const auto &used = actual_intervals[i];
        if (end <= used.actual_start)
            return i;
        if (address < uint64_t(used.actual_start) + used.actual_bytes)
            return SIZE_MAX;
    }
    return actual_count;
}

void GmuDynamicReservations::insert(Position hole, uint32_t bytes)
{
    for (size_t at = actual_count; at > hole.insert_at; --at)
        actual_intervals[at] = actual_intervals[at - 1];
    actual_intervals[hole.insert_at] = {hole.start, bytes};
    ++actual_count;
}

