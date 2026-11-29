# SPDX-License-Identifier: MIT
# Local test servers for kiln-manage's tests/rented_live.rs: OpenSSH (SFTP, password and key) and vsftpd three ways
# (explicit FTPS, implicit FTPS, plain FTP), Debian's own packages on the official debian image. Never published beyond
# 127.0.0.1 (run.sh); the password is a throwaway test value.
FROM debian:trixie-slim
RUN apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends openssh-server vsftpd openssl >/dev/null \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -m -s /bin/bash kiln && echo 'kiln:kiln-test-pass' | chpasswd \
    && mkdir -p /home/kiln/game /home/kiln/.ssh /run/sshd /var/run/vsftpd/empty \
    && echo '{"name":"rented test"}' > /home/kiln/game/enshrouded_server.json \
    && chown -R kiln:kiln /home/kiln && chmod 700 /home/kiln/.ssh \
    && openssl req -x509 -newkey rsa:2048 -nodes -days 30 -subj "/CN=kiln-rented-test" -keyout /etc/ssl/private/vsftpd.key -out /etc/ssl/certs/vsftpd.pem 2>/dev/null \
    && ssh-keygen -A >/dev/null
COPY vsftpd-*.conf /etc/
COPY sshd-test.conf /etc/ssh/sshd_config.d/kiln-test.conf
COPY start.sh /start.sh
CMD ["/bin/sh", "/start.sh"]
