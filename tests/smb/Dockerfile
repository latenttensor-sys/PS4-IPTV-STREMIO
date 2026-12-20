# V7 Player SMB tests: a stock Samba server (Debian's package), nothing else. Built and run only on the PC.
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends samba iproute2 && rm -rf /var/lib/apt/lists/*
COPY smb.conf /etc/samba/smb.conf
COPY smb-nt1.conf /etc/samba/smb-nt1.conf
COPY start.sh /start.sh
EXPOSE 445
CMD ["/bin/sh", "/start.sh"]
