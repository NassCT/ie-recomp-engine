#!/bin/bash
# local test server (never production)
cd /tmp/ie-work/versus-ie1/srv
BIN=/tmp/ie-work/versus-ie1/bin/ie-recomp-server
[ -f server.pid ] && kill $(cat server.pid) 2>/dev/null && sleep 1
[ -f key ] || head -c 32 /dev/urandom | base64 > key
env DATABASE_URL=postgres://postgres:postgres@localhost:5432/versus_ie1_night PUBLIC_URL=http://127.0.0.1:48340 ACCOUNT_URL=http://127.0.0.1:48340 \
 BIND_ADDR=127.0.0.1:48340 TRUST_PROXY=false MASTER_KEY=$(cat key) MAIL_MODE=dry-run ONLINE_ENABLED=true ONLINE_IE2_ENABLED=true ONLINE_DEV_TOOLS=true ${SRVX:-} ONLINE_STATE_ENABLED=${STATE:-true} RUST_LOG=info \
 CONTACT_EMAIL=contact@example.org nohup $BIN > server.log 2>&1 &
echo $! > server.pid; sleep 3; curl -s http://127.0.0.1:48340/ready; tail -3 server.log
