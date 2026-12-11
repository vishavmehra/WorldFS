#!/bin/sh
# tools/check_includes.sh — fail if qnx/ includes anything not allowed.
# Allowed: our own headers ("..."), and system headers on the list below.
# devctl: the wfs-armdrv devctl command codes (requested by lane L8). img/img.h stays off the list:
# the JPEG decoder is our own, with no libimg.
# sys/poll: poll() is POSIX, approved for the wfs-eyes socket wait (no epoll; that stays banned).
# sys/slog2: the QNX system logger (libslog2), the one way wfs-ctrl and wfs-safety write a message after
# start-up (qnx/safety/rtlog.h); a stderr write could block the stop path.
ALLOWED='^(assert|ctype|devctl|errno|fcntl|float|inttypes|limits|math|pthread|sched|signal|spawn|stdarg|stdatomic|stdbool|stddef|stdint|stdio|stdlib|string|time|unistd|dirent|arpa/inet|netinet/in|netinet/tcp|sys/dispatch|sys/iofunc|sys/iomsg|sys/mman|sys/neutrino|sys/netmgr|sys/poll|sys/procmgr|sys/resmgr|sys/siginfo|sys/slog2|sys/socket|sys/stat|sys/syspage|sys/trace|sys/types|sys/utsname|sys/wait)\.h$'
# "# include <x>" and "#  include <x>" are legal C, so the pattern allows space after the hash.
bad=$(grep -rhoE '#[[:space:]]*include[[:space:]]*<[^>]+>' qnx/ \
      | sed -E 's/#[[:space:]]*include[[:space:]]*<([^>]+)>/\1/' \
      | sort -u | grep -vE "$ALLOWED")
if [ -n "$bad" ]; then
  echo "Headers not on the allowed list:"; echo "$bad"
  echo "If one ships with QNX SDP 8.0, add it to the list in this script and to docs/dependencies.md 2.1."
  exit 1
fi
