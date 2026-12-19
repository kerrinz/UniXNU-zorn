"""23G90 persistent Data geometry. The UFS start stays at GiB 59 of 64."""
import os
import struct


def add_data_size(parser):
    # One header and eight bitmap blocks per GiB must also fit.
    parser.add_argument('--data-size-gib', type=int, choices=range(1, 5),
                        default=os.environ.get('UNIXNU_DATA_GIB', '4'),
                        help='persistent Data GiB (UNIXNU_DATA_GIB, default 4)')
    return parser


def validate_size(parser, args):
    # argparse does not check choices on a string default from the environment.
    if args.data_size_gib not in range(1, 5):
        parser.error('UNIXNU_DATA_GIB must be 1 to 4')


def validate_seed(info, gib, header):
    if gib not in range(1, 5) or not info['packed'] or info['bytes'] != gib << 30:
        raise ValueError(f'Expected a packed {gib} GiB Data seed, got {info["bytes"]} logical bytes')
    if gib != 4 or header[1024:1026] == b'HX':
        if header[1024:1028] != b'HX\x00\x05':
            raise ValueError('Custom Data requires an HFSX seed')
        block, count = struct.unpack_from('>II', header, 1064)
        if block != 4096 or block * count != info['bytes']:
            raise ValueError('HFSX allocation blocks differ from packed Data geometry')
