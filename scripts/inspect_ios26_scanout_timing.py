"""Summarize validated K80 DSI completion timings."""

def latency_percentiles(values):
    if not values:
        return None
    ordered = sorted(values)
    return {**{f'p{p}_us': ordered[(p * len(ordered) + 99) // 100 - 1] for p in (50, 95, 99)},
            'max_us': ordered[-1], 'samples': len(ordered)}


def scanout_prefix(stat, duration_us, frames):
    end = stat['start_us'] + duration_us
    if stat['result'] != 'restored' or end > stat['stop_us']:
        return None
    # A capped record has no stop timestamp for the last attempted swap.
    # The last confirmed completion is a conservative coverage bound.
    if stat['cap_reached'] and (not frames or frames[-1]['completed_us'] < end):
        return None
    prefix = [row for row in frames if row['completed_us'] <= end]
    result = dict(window_us=duration_us, confirmed_DSI_swaps=len(prefix),
                  confirmed_DSI_swaps_per_second=len(prefix) * 1_000_000 / duration_us,
                  gap=latency_percentiles([b['completed_us'] - a['completed_us']
                                           for a, b in zip(prefix, prefix[1:])]))
    if 'sampled_RGB_grid_points' in stat:
        changed = sum(row['sampled_RGB_changed'] for row in prefix)
        result.update(sampled_RGB_grid_points=stat['sampled_RGB_grid_points'],
                      swaps_with_changed_RGB_samples=changed,
                      changed_sampled_RGB_swaps_per_second=changed * 1_000_000 / duration_us)
    return result
