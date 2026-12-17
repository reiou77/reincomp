"""Compiler selection shared by the portable player and desktop release commands."""
import os
from pathlib import Path


def add_compiler_options(parser):
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--native', type=Path, metavar='TOOLS',
                       help='use native compiler tools in TOOLS (default: build-output/native-tools)')
    group.add_argument('--browser', action='store_true',
                       help='opt in to compiling the EXE in a browser')
    parser.add_argument('--check', type=int, default=0, metavar='N',
                        help='compare N native shards, player methods and the link with the WebAssembly tools')


def compiler(parser, args, configured=None):
    if args.check < 0:
        parser.error('--check must be non-negative')
    if args.browser:
        if args.check or getattr(args, 'resume', False) or getattr(args, 'shards', None):
            parser.error('--check, --resume and --shards require the native compiler')
        return None
    tools = Path(args.native or configured or os.environ.get('REINCOMP_NATIVE_TOOLS')
                 or 'build-output/native-tools').resolve()
    if not (tools / 'tools.json').is_file():
        parser.error(f'{tools} has no tools.json. Build the tools with recompiler/native/build_tools.py, '
                     'specify --native TOOLS or use --browser.')
    return tools
