#!/bin/sh
# tests/contracts/c_no_linux_calls.sh -- PROTECTED contract test (docs/testing.md section 3).
# Add only; never skip or loosen.
#
# qnx/ must not use Linux-only calls: they do not exist on QNX 8.0 or behave differently.
cd "$(dirname "$0")/../.." || exit 2

# Digits are in the character classes so that epoll_create1, signalfd4, inotify_init1 match:
# \b needs a non-word character after the name, and a digit is a word character.
PATTERN='\b(epoll_[a-z0-9_]*|inotify_[a-z0-9_]*|timerfd_[a-z0-9_]*|signalfd[a-z0-9_]*'
PATTERN="$PATTERN"'|eventfd[a-z0-9_]*|io_uring_[a-z0-9_]*|prctl|sched_setaffinity)\b|/proc/self'

if [ ! -d qnx ]; then
    echo "c_no_linux_calls: PASS"
    exit 0
fi

# Only *.c and *.h; /dev/null forces file names in the output.
hits=$(find qnx -type f \( -name '*.c' -o -name '*.h' \) -exec grep -nE "$PATTERN" /dev/null {} +)
if [ -n "$hits" ]; then
    echo "$hits"
    echo "c_no_linux_calls: FAIL"
    exit 1
fi
echo "c_no_linux_calls: PASS"
