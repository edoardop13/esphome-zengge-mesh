"""Direct control of Zengge / Hao Deng Bluetooth mesh lights."""

import esphome.codegen as cg
from esphome.components import esp32_ble, esp32_ble_client, esp32_ble_tracker
from esphome.components.esp32_ble import BTLoggers
import esphome.config_validation as cv
from esphome.const import CONF_ID

AUTO_LOAD = ["esp32_ble_client"]
DEPENDENCIES = ["esp32_ble_tracker"]

CONF_MESH_NAME = "mesh_name"
CONF_MESH_PASSWORD = "mesh_password"

zengge_mesh_ns = cg.esphome_ns.namespace("zengge_mesh")
ZenggeMesh = zengge_mesh_ns.class_("ZenggeMesh", esp32_ble_client.BLEClientBase)


def _credential(value):
    value = cv.string_strict(value)
    if not 1 <= len(value.encode()) <= 16:
        raise cv.Invalid("Must be 1 to 16 bytes long")
    return value


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(ZenggeMesh),
            # Factory credentials, valid for lights not paired with an account.
            cv.Optional(CONF_MESH_NAME, default="ZenggeMesh"): _credential,
            cv.Optional(CONF_MESH_PASSWORD, default="ZenggeTechnology"): _credential,
        }
    )
    .extend(esp32_ble_tracker.ESP_BLE_DEVICE_SCHEMA)
    .extend(cv.COMPONENT_SCHEMA),
    esp32_ble.consume_connection_slots(1, "zengge_mesh"),
)


async def to_code(config):
    esp32_ble.register_bt_logger(BTLoggers.GATT, BTLoggers.SMP)
    cg.add_define("USE_ESP32_BLE_UUID")
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await esp32_ble_tracker.register_client(var, config)
    cg.add(var.set_mesh_name(config[CONF_MESH_NAME]))
    cg.add(var.set_mesh_password(config[CONF_MESH_PASSWORD]))
