# The hosted Kiln MCP server (https://frostdev.io/kiln/mcp; docs/kiln/modding/mcp.md): a release's Linux `kiln`
# (sdk/kiln, built on Ubuntu 22.04 against glibc 2.35 by tools/release/release.sh) on the same Ubuntu. Nothing else is
# installed: the server makes no outbound connection and reads only the bundle mounted at /data (read-only).
# Built on the server by deploy.sh from a staging folder holding this file, compose.yml and `kiln`.
FROM ubuntu:22.04
COPY kiln /usr/local/bin/kiln
RUN chmod 0755 /usr/local/bin/kiln && /usr/local/bin/kiln --version
USER 1000:1000
ENV HOME=/tmp KILN_DATA_DIR=/tmp/kiln
EXPOSE 8777
ENTRYPOINT ["/usr/local/bin/kiln", "mcp"]
# compose.yml gives the real arguments; alone, the image serves a bundle mounted at /data on loopback
CMD ["--http", "127.0.0.1:8777", "--path", "/kiln/mcp", "--data", "/data/current.zip"]
