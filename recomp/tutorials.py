"""Verified XCX DE 2.0.0 sites for tutorials of our own in the game's tip window (runtime/tutorials.c).

The game keeps a byte per tip in its save: bit 0 the tip was shown (it is listed in Gameplay Tips), bit 1 it was read
there (no red dot). Four small functions take a tip's row and get or set those bits. For the rows the runtime adds they
answer from the mod state instead, so the game's save is neither read nor written for them. The fifth hook is where the
Gameplay Tips screen is asked for: the runtime's rows are put in the tables before it reads them.
Another build gets no hooks and no tutorials.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

SET_SEEN = 0x34ed20
GET_SEEN = 0x34ed90
SET_READ = 0x34ee10
GET_READ = 0x34ee80
OPEN_LIST = 0x9307e0
HOOKS = {SET_SEEN: 'if (rt_tutorial_mark(c, 1, 1)) return;', GET_SEEN: 'if (rt_tutorial_mark(c, 1, 0)) return;',
         SET_READ: 'if (rt_tutorial_mark(c, 2, 1)) return;', GET_READ: 'if (rt_tutorial_mark(c, 2, 0)) return;',
         OPEN_LIST: 'rt_tutorials_tables();'}
WORDS = {SET_SEEN: 0xa9be7bfd, GET_SEEN: 0xa9be7bfd, SET_READ: 0xa9be7bfd, GET_READ: 0xa9be7bfd, OPEN_LIST: 0xd10103ff}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; a pinned build whose words differ is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Tutorials: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Tutorials: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')


def validate_patches(table):
    """An instruction patch on a hooked function's first instruction would replace what the hook sits in front of."""
    for off in table.sites.get('main', {}):
        if off in HOOKS:
            raise ValueError(f'Tutorials: patch at the hooked entry main+{off:#x}')
