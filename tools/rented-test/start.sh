#!/bin/sh
# the test key (run.sh mounts its public half), then the four servers
[ -f /keys/id.pub ] && cp /keys/id.pub /home/kiln/.ssh/authorized_keys && chown kiln:kiln /home/kiln/.ssh/authorized_keys && chmod 600 /home/kiln/.ssh/authorized_keys
for m in explicit implicit plain; do vsftpd /etc/vsftpd-$m.conf & done
exec /usr/sbin/sshd -D -e
