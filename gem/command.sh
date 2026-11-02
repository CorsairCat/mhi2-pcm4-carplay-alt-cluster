#!/bin/sh
# A direct invocation runs diagnostics; sourcing this file has no side effects.
case ${0##*/} in
    command.sh) /bin/sh "${0%/*}/custom.sh" ;;
esac
