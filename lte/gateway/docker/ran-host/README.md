# RAN host gateway

Runs a RAN host as a Magma gateway: `control_proxy` and `magmad` check in to
Orc8r, and `gnbd` reports the state of the OCUDU containers on the host. The
gateway lives in the same LTE network as the AGW, with no cellular config.

`gnbd` reads the Docker Engine API through `/var/run/docker.sock` and only
sends GET requests: it never starts, stops or changes a container.

## Images

`gnbd` and the `GnbD` mconfig are new, so released images do not have them.
Build both images from this branch:

```bash
cd $MAGMA_ROOT/lte/gateway/docker
docker compose --compatibility --profile ovs build gateway_python gateway_c
```

The `ovs` profile is needed only so the AGW compose file validates
(`pipelined` depends on `gateway_ovs`); it does not build the OVS image.

Then point `AGW_PYTHON_IMAGE` and `AGW_C_IMAGE` at the built tags (the
defaults are `agw_gateway_python:latest` and `agw_gateway_c:latest`).

## Run

1. Start an Orc8r (for example `orc8r/cloud/docker`).
2. Register the gateway and its gNB components:

   ```bash
   NETWORK=lte_ran GATEWAY=ranhost1 GNB_COMPONENTS=ocudu-cu:cu,ocudu-du:du ./setup.sh
   ```

   `ORC8R_API` and `ORC8R_CERTS` point at the Orc8r REST API and its admin
   certificates; the defaults match a local `orc8r/cloud/docker` Orc8r.
3. Start the gateway, with `ORC8R_IP` set to the Orc8r host:

   ```bash
   ORC8R_IP=10.0.0.10 docker compose up -d
   ```

## Check

```bash
curl -sk --cert admin_operator.pem --key admin_operator.key.pem \
  https://localhost:9443/magma/v1/lte/lte_ran/gateways/ranhost1/gnb/components
```

Each configured component reports its container `state` (`running`,
`exited`, ...), `missing` when no container has that name, or `unknown` when
Docker cannot be reached.

The component list is per gateway: `GET` / `PUT
/lte/{network_id}/gateways/{gateway_id}/gnb`.
