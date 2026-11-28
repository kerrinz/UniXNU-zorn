/* SPDX-License-Identifier: GPL-2.0-only */
bool NativeClockRoot::irisInterfaceIsAlwaysOn26(const NativeClockFirmwareConsumer &input,
    const NativeClockFirmwareNode &gcc, IORecursiveLock *startup)
{
    if (!NativeClockFirmwareNamespace::normal() || !startup || !IORecursiveLockHaveLock(startup) ||
        !registry_.framework_.prepare_gate || !input.lifetime || !input.node ||
        input.node_state != ClockPropertyState::Present || !gcc.lifetime || gcc.clock_cells != 1)
        return false;
    const auto &node = *input.node;
    if (!node.lifetime || !NativeClockFirmwareNamespace::equal(node.full_name,node.full_name_extent,"/videocc",sizeof("/videocc")) ||
        node.clocks_state != ClockPropertyState::Present || node.clock_count != 4 || node.name_count != 4 ||
        !span(node.clocks,4,sizeof(*node.clocks),alignof(NativeClockFirmwareSpecifier)) ||
        !span(node.clock_names,4,sizeof(char *),alignof(char *)) || !span(node.name_extents,4,sizeof(size_t),alignof(size_t)) ||
        !NativeClockFirmwareNamespace::equal(node.clock_names[3],node.name_extents[3],"iface",sizeof("iface")))
        return false;
    const auto &spec = node.clocks[3];
    if (spec.provider != &gcc || spec.argument_count != 1 ||
        !span(spec.arguments,1,sizeof(uint32_t),alignof(uint32_t)) || spec.arguments[0] != 187)
        return false;
    IORecursiveLockLock(registry_.framework_.prepare_gate);
    const auto got = firmware_.provider(spec);
    const bool ready = !stopped_ && !registry_.stopped_ && !registry_.pending_ &&
        got.returned && got.source_status == 0 && !got.hardware;
    IORecursiveLockUnlock(registry_.framework_.prepare_gate);
    return ready;
}
