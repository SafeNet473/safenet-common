#!/bin/sh
# Host tests for safenet-common. No hardware, no SDK: a C compiler is enough.
#   tests/run.sh
set -e
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc -std=c11 -Wall -Wextra -Werror -Isn_prov -o "$out/prov" \
	tests/test_sn_prov_parse.c sn_prov/sn_prov_parse.c
"$out/prov"
# The protocol headers must compile on their own (their static asserts check
# every wire struct's size).
for h in safenet_proto.h sn_link.h sn_prov/sn_prov_proto.h; do
	echo "#include \"$h\"" | cc -std=c11 -Wall -Wextra -Werror -I. -x c -c -o "$out/h.o" -
done
echo "safenet-common: all host tests passed"
