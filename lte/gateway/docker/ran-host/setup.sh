#!/usr/bin/env bash
# Copyright 2026 The Magma Authors.
#
# This source code is licensed under the BSD-style license found in the
# LICENSE file in the root directory of this source tree.
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# Idempotent setup of a RAN host gateway, run on the host before
# `docker compose up -d` here: writes the gateway identity into .ran-host/
# and registers, through the Orc8r REST API, the LTE network (if missing),
# the default tier, the gateway and the gNB components gnbd watches.
set -euo pipefail
cd "$(dirname "$0")"

NETWORK=${NETWORK:-lte_ran}
GATEWAY=${GATEWAY:-ranhost1}
# container_name:role pairs, comma separated.
GNB_COMPONENTS=${GNB_COMPONENTS:-ocudu-cu:cu,ocudu-du:du}
ORC8R_API=${ORC8R_API:-https://localhost:9443/magma/v1}
# rootCA.pem, admin_operator.pem and admin_operator.key.pem of the Orc8r.
ORC8R_CERTS=${ORC8R_CERTS:-../../../../.cache/test_certs}

for file in rootCA.pem admin_operator.pem admin_operator.key.pem; do
  [[ -s "$ORC8R_CERTS/$file" ]] || { echo "missing $ORC8R_CERTS/$file (set ORC8R_CERTS)"; exit 1; }
done

# The gateway identity: a snowflake (hardware ID), a challenge key, the
# Orc8r root CA, and a throwaway cert for control_proxy's local listener.
mkdir -p .ran-host/certs
new_uuid() {
  uuidgen 2>/dev/null || cat /proc/sys/kernel/random/uuid 2>/dev/null ||
    python3 -c 'import uuid; print(uuid.uuid4())'
}
[[ -s .ran-host/snowflake ]] || new_uuid | tr 'A-Z' 'a-z' > .ran-host/snowflake
cp "$ORC8R_CERTS/rootCA.pem" .ran-host/certs/rootCA.pem
[[ -s .ran-host/certs/gw_challenge.key ]] ||
  openssl ecparam -name secp384r1 -genkey -noout -out .ran-host/certs/gw_challenge.key
# MSYS_NO_PATHCONV keeps Git Bash on Windows from turning -subj into a file path.
[[ -s .ran-host/certs/controller.crt ]] ||
  MSYS_NO_PATHCONV=1 openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -subj /CN=control_proxy.local \
    -keyout .ran-host/certs/controller.key -out .ran-host/certs/controller.crt 2>/dev/null
HWID=$(cat .ran-host/snowflake)
KEY=$(openssl ec -in .ran-host/certs/gw_challenge.key -pubout -outform DER 2>/dev/null | base64 | tr -d '\n')

RESPONSE=$(mktemp)
trap 'rm -f "$RESPONSE"' EXIT
api() {  # api METHOD PATH [JSON]; prints the HTTP status
  curl -sk -o "$RESPONSE" -w '%{http_code}' \
    --cert "$ORC8R_CERTS/admin_operator.pem" --key "$ORC8R_CERTS/admin_operator.key.pem" \
    -H 'Content-Type: application/json' -X "$1" "$ORC8R_API$2" ${3:+-d "$3"}
}
ensure() {  # ensure WHAT GET_PATH POST_PATH JSON
  if [[ $(api GET "$2") == 200 ]]; then echo "$1: exists"; return; fi
  local code; code=$(api POST "$3" "$4")
  [[ $code == 201 || $code == 200 ]] || { echo "$1: HTTP $code $(cat "$RESPONSE")"; exit 1; }
  echo "$1: created"
}

until [[ $(api GET /networks) == 200 ]]; do echo "waiting for the Orc8r API..."; sleep 3; done

# The RAN host joins the same LTE network as the AGW; this only creates the
# network when it does not exist yet.
ensure "network $NETWORK" "/lte/$NETWORK" /lte '{
  "id": "'"$NETWORK"'", "name": "'"$NETWORK"'", "description": "LTE network with a RAN host gateway",
  "dns": {"enable_caching": false, "local_ttl": 0, "records": []},
  "cellular": {
    "epc": {"lte_auth_amf": "gAA=", "lte_auth_op": "EREREREREREREREREREREQ==", "mcc": "001", "mnc": "01",
            "tac": 1, "hss_relay_enabled": false, "gx_gy_relay_enabled": false},
    "ran": {"bandwidth_mhz": 20, "tdd_config": {"earfcndl": 44590, "special_subframe_pattern": 7, "subframe_assignment": 2}}
  }}'
ensure "tier default" "/networks/$NETWORK/tiers/default" "/networks/$NETWORK/tiers" \
  '{"id": "default", "version": "0.0.0-0", "images": [], "gateways": []}'
# A plain magmad gateway: no cellular config, so no AGW service mconfig.
ensure "gateway $GATEWAY ($HWID)" "/networks/$NETWORK/gateways/$GATEWAY" "/networks/$NETWORK/gateways" '{
  "id": "'"$GATEWAY"'", "name": "RAN host", "description": "ran-host compose", "tier": "default",
  "device": {"hardware_id": "'"$HWID"'", "key": {"key_type": "SOFTWARE_ECDSA_SHA256", "key": "'"$KEY"'"}},
  "magmad": {"autoupgrade_enabled": false, "autoupgrade_poll_interval": 300, "checkin_interval": 15, "checkin_timeout": 10}}'
# A gateway left registered from an earlier .ran-host/ would make check-in fail
# silently with this run's new identity.
[[ $(api GET "/networks/$NETWORK/gateways/$GATEWAY/device") == 200 ]] && grep -q "\"$HWID\"" "$RESPONSE" || {
  echo "gateway $GATEWAY is registered with another hardware ID; delete it or set GATEWAY"; exit 1; }

components=""
IFS=',' read -ra pairs <<< "$GNB_COMPONENTS"
for pair in "${pairs[@]}"; do
  components+="${components:+,}{\"container_name\": \"${pair%%:*}\", \"role\": \"${pair#*:}\"}"
done
code=$(api PUT "/lte/$NETWORK/gateways/$GATEWAY/gnb" '{"components": ['"$components"']}')
[[ $code == 204 ]] || { echo "gnb components: HTTP $code $(cat "$RESPONSE")"; exit 1; }
echo "gnb components: $GNB_COMPONENTS"
echo "network=$NETWORK gateway=$GATEWAY hardware_id=$HWID"
