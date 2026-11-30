# kinatric_httpd

For quadruped robots running Ubuntu 24.04 ARM64 (`aarch64`). The onboard computer requires the OpenSSL 3 runtime libraries and a running `kinatric_gateway.service`.

## Install and Start

Copy `releases/kinatric_httpd-linux-aarch64.tar.gz` to the robot, then run the following on its onboard computer:

```bash
tar -xzf kinatric_httpd-linux-aarch64.tar.gz
cd kinatric_httpd
sudo bash deploy/install.sh
sudo systemctl enable --now kinatric_httpd.service
```

Connect your computer or phone to the same LAN and open `http://ROBOT_IP:8443/`. Click "Connect Device" in the controller menu. The default control token for a first-time installation is **123**, which is prefilled on the page. API documentation is available at `/api.html`. On hardware, start the motion session using Select or SA on the local controller, following the onboard procedure.

## Customize the Configuration

The installation directory is `/opt/kinatric_httpd`. The first installation creates `/etc/kinatric/kinatric_httpd.json`, reading the external DDS domain ID and network interface from the running gateway. Subsequent installations preserve the existing configuration.

| Setting | Initial Value and Configuration |
|---|---|
| `device_id` | Defaults to the onboard computer's hostname. Set this to the actual device identifier if needed. |
| `bind`, `port` | Listens on `0.0.0.0:8443` by default. You can specify the robot's LAN IP address and port. |
| `dds` | The domain ID and network interface match the external parameters of the local `d2_edge` process. Check them with `pgrep -a -x d2_edge`. If the gateway uses the loopback interface, use `lo` and `127.0.0.1`. |
| `apps.operator.token_sha256` | Defaults to the hash of `123`. To change the token, update this field and enter the new plaintext token on the web page. |
| `cert`, `key` | Uses HTTP by default. To enable HTTPS, set both the certificate and private key paths at the top level of the JSON configuration. |

To change the token, generate a new plaintext token and its hash on the onboard computer:

```bash
APP_TOKEN=$(openssl rand -hex 32)
printf '%s\n' "$APP_TOKEN"
printf '%s' "$APP_TOKEN" | sha256sum | cut -d ' ' -f1
```

Enter the first output line on the web page and save the second line in `token_sha256`. Restart the service after updating the configuration:

```bash
sudoedit /etc/kinatric/kinatric_httpd.json
sudo systemctl restart kinatric_httpd.service
sudo journalctl -u kinatric_httpd.service -n 30 --no-pager
```

## Licensing policy

Kinatric-owned software is licensed under **GPL-3.0-or-later**. See [LICENSING.md](LICENSING.md), [LICENSE](LICENSE), and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for scope and upstream notices.
