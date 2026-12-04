"""Extract pinned fpSup home-page ARM string helpers without rewriting them."""


def _slice(home, start_marker, end_marker):
    start = home.index(start_marker)
    end = home.index(end_marker, start)
    return home[start:end]


def string_resolver(home, symbol):
    """Return the upstream ARM str_res body under a caller-selected symbol."""
    body = _slice(home, '    "str_res:\\n"', '    "str_own:\\n"')
    body = body.replace('str_res:', symbol + ':', 1)
    return ('__asm__(".arm\\n.balign 4\\n.global ' + symbol + '\\n"\n' + body + ');\n')


def string_owner_stubs(home):
    """Return upstream str_own/str_rem wrappers and their pointer words."""
    body = _slice(home, '    "str_own:\\n"', '    ".thumb\\n");')
    return ('__asm__(".arm\\n.balign 4\\n.global str_own, str_rem\\n"\n' + body + ');\n')
