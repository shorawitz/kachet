#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 David Christensen
# SPDX-License-Identifier: CC0-1.0
#
# Collects every translatable string in Kachet into po/kachet.pot, the template
# translators start from. Run it from anywhere after changing user-visible text.
# Needs xgettext (package gettext).
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# Menu titles live in the XML GUI file, which xgettext can't read: write them out as
# i18n() calls (with their context, if any) for it to pick up.
python3 -I - src/kachetui.rc > "$work/rc.cpp" <<'EOF'
import sys
import xml.etree.ElementTree as ET

def literal(text):
    return '"' + text.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n') + '"'

for path in sys.argv[1:]:
    for element in ET.parse(path).iter():
        if element.tag.lower() == 'text' and element.text and element.text.strip():
            context = element.get('context')
            line = 'i18nc(%s, %s);' % (literal(context), literal(element.text)) if context else 'i18n(%s);' % literal(element.text)
            print('// i18n: file: %s' % path)
            print(line)
EOF

version="$(sed -n 's/^project(kachet VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)"
mkdir -p po
# The keywords KI18n defines (see KLocalizedString's documentation).
find src -name '*.cpp' -o -name '*.h' | sort > "$work/files"
echo "$work/rc.cpp" >> "$work/files"
xgettext --from-code=UTF-8 --c++ --kde \
    --keyword=i18n:1 --keyword=i18nc:1c,2 --keyword=i18np:1,2 --keyword=i18ncp:1c,2,3 \
    --keyword=ki18n:1 --keyword=ki18nc:1c,2 --keyword=ki18np:1,2 --keyword=ki18ncp:1c,2,3 \
    --keyword=xi18n:1 --keyword=xi18nc:1c,2 --keyword=xi18np:1,2 --keyword=xi18ncp:1c,2,3 \
    --keyword=kxi18n:1 --keyword=kxi18nc:1c,2 --keyword=kxi18np:1,2 --keyword=kxi18ncp:1c,2,3 \
    --keyword=I18N_NOOP:1 --keyword=I18NC_NOOP:1c,2 \
    --add-comments=i18n: --sort-by-file \
    --package-name=kachet --package-version="$version" \
    --copyright-holder="David Christensen" \
    --msgid-bugs-address=https://github.com/shorawitz/kachet/issues \
    --files-from="$work/files" \
    --output=po/kachet.pot

# Paths relative to the repository, whatever the temporary folder was called.
sed -i "s|$work/rc.cpp|src/kachetui.rc|g" po/kachet.pot
echo "Wrote po/kachet.pot: $(grep -c '^msgid ' po/kachet.pot) strings."
