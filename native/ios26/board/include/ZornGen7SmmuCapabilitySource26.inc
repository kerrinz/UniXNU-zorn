/* SPDX-License-Identifier: GPL-2.0-only */
namespace ZornGen7SmmuCapabilitySource26 {
static int sourceIdSizeToBits(int size)
{
	switch (size) {
	case 0:
		return 32;
	case 1:
		return 36;
	case 2:
		return 40;
	case 3:
		return 42;
	case 4:
		return 44;
	case 5:
	default:
		return 48;
	}
}
}
