/* SPDX-License-Identifier: GPL-2.0-only */
// CPU construction only: distinct MXC consumer, existing NativeVddRail and
// source VDD class. The VIDEOCC clock provider is not registered by this call.
IOReturn prepareIrisPllRail26();
// Normal retirement before any clock has borrowed this rail. Publication
// transfers the consumer lifetime to the provider and forbids this CPU path.
IOReturn retireUnusedIrisPllRail26();
