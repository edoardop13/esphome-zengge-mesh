# ESPHome Zengge Mesh

Control Zengge Bluetooth mesh lights, the ones that use the **Hao Deng** app and advertise as
`ZenggeMesh`, directly from an ESP32 running [ESPHome](https://esphome.io).

- Local only: no cloud, no account, no app, no MQTT.
- Lights appear in Home Assistant through its standard ESPHome integration.
- Also works without Home Assistant, from the ESP32's own web page.
- On/off, brightness, RGB and white temperature, for each light or for all of them at once.
- Follows changes made elsewhere, such as with the physical remote.

The ESP32 connects to the light with the best signal, and the mesh relays commands to the others.

## Tested with

| | |
|---|---|
| Lights | One 4-pack of GEYUEYA 5W RGB+CCT recessed spotlights, never paired with the app |
| Board | Seeed Studio XIAO ESP32-C6 |
| ESPHome | 2026.12.2, ESP-IDF framework |

Nothing else has been tested. Other `ZenggeMesh` lights may work; reports are welcome.

## Install

1. Copy [`example.yaml`](example.yaml) and [`secrets.example.yaml`](secrets.example.yaml) (as
   `secrets.yaml`) into a folder, and fill in the secrets. Wi-Fi must be 2.4 GHz.
2. With a board other than the XIAO ESP32-C6, change `variant` and remove the `output:` block.
3. Connect the board over USB and run `uvx --python 3.13 esphome@2026.12.2 run example.yaml`.
4. Read the addresses of your lights in the log and add one `light` entry for each:

   ```
   Found light: mesh_address 0x20, signal -72 dBm
   ```

5. Add the device that Home Assistant discovers, or open `http://zengge-bridge.local`.

## Configuration

```yaml
external_components:
  - source: github://edoardop13/esphome-zengge-mesh
    components: [zengge_mesh]

esp32_ble_tracker:

zengge_mesh:

light:
  - platform: zengge_mesh
    name: Spotlight 1
    mesh_address: 0x20
  - platform: zengge_mesh
    name: All spotlights
    mesh_address: all
```

`zengge_mesh:`

- **mesh_name**, **mesh_password** (optional, 1 to 16 bytes): the credentials of the mesh. The
  defaults are the factory ones, for lights that are not paired with an account.

`light:`

- **mesh_address** (required): 1 to 254, or `all` to reach the whole mesh with a single command.
  The `all` light is on while any light is on.
- **cold_white_color_temperature**, **warm_white_color_temperature** (optional): default to 6500 K
  and 2700 K.
- All other options of an ESPHome light.

## Security

**Lights that were never paired use factory credentials, which are the same for everyone and
public.** Anyone within Bluetooth range can:

- switch them and change their colour;
- move them to a mesh of their own, so that you lose control of them until they are reset.

The lights are never given your Wi-Fi password, so this does not expose it.

### Why this project does not change the credentials

The protocol allows writing a private mesh name and password to each light, and this component can
already log in with them. It does not write them, on purpose:

- **A light could become unreachable.** The change takes several writes, one light at a time. If it
  is interrupted, a light can be left with credentials nobody knows. I have not yet confirmed a
  reliable way to reset these lights.
- **The physical remote could stop working.** It probably relies on the factory credentials, and I
  do not know whether it can be paired again.
- **It has not been tested** on real lights by this project.

It may come later as an optional feature, once resetting a light is proven to work. Until then, do
not use these lights where someone else controlling them would be a problem.

The ESP32 itself is protected: the example encrypts the Home Assistant connection and sets passwords
for the web page and for updates. The web page uses plain HTTP, so keep it on your own network.

## Troubleshooting

- **Weak signal or lost connection on a XIAO ESP32-C6.** Its antenna switch must be turned on by the
  firmware, which the `output:` block in the example does. Here it improved Wi-Fi from -78 to -61 dBm.
- **`rejected mesh_name / mesh_password`.** The lights are paired with an account: use that mesh's
  credentials, or reset the lights.
- **`get_descr_by_char_handle error, status=10`.** Harmless: these lights lack a standard
  notification descriptor.

## Tests

Checks the packets and encryption against an independent Python implementation:

    uv run --no-project --python 3.13 --with esphome==2026.12.2 --with pycryptodome python tests/test_protocol.py

## Credits

The protocol comes from [Zengge-Home](https://github.com/SleepyNinja0o/Zengge-Home) (MIT), a Home
Assistant integration for the same lights by Austin Parsons, hence the second name in the licence.

This project is not affiliated with Zengge, Hao Deng or GEYUEYA. MIT licensed, use it at your own risk.
