#!/bin/sh
# SPDX-FileCopyrightText: 2026 Scott Parlane
# SPDX-License-Identifier: GPL-3.0-only
# go.sh WORK [SEED [TIMES]]: build the test, and run it. It's for Linux. WORK is where to put it all
set -eu
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1/include/sys"
cp "$here/types.h" "$1/include/sys/"
gcc -std=gnu99 -O1 -g -Wall -Wextra -Wshadow -Wvla -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
	-I"$1/include" -I"$here/.." -o "$1/test" "$here/test.c" "$here/../report.c"
"$1/test" "${2:-1}" "${3:-200000}"
