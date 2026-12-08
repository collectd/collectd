#!/bin/sh

DEFAULT_VERSION="5.13.0"

# A tarball says which version it was made from, also where "configure" is
# generated again from it, without a git repository.
if [ -f .tarball-version ]; then
	VERSION="`cat .tarball-version`"
elif [ -d .git ]; then
	VERSION="`git describe --tags --dirty=+ --abbrev=7 2> /dev/null | sed -e '/^collectd-/!d' -e 's///' -e 'y/-/./'`"
fi

if test -z "$VERSION"; then
	VERSION="$DEFAULT_VERSION"
fi

printf "%s" "$VERSION"
