import esphome.codegen as cg
from esphome.components import light
import esphome.config_validation as cv
from esphome.const import (
    CONF_COLD_WHITE_COLOR_TEMPERATURE,
    CONF_DEFAULT_TRANSITION_LENGTH,
    CONF_GAMMA_CORRECT,
    CONF_OUTPUT_ID,
    CONF_WARM_WHITE_COLOR_TEMPERATURE,
)

from . import ZenggeMesh, zengge_mesh_ns

DEPENDENCIES = ["zengge_mesh"]

CONF_MESH_ADDRESS = "mesh_address"
CONF_ZENGGE_MESH_ID = "zengge_mesh_id"

ALL_LIGHTS = 0xFFFF

def _mesh_address(value):
    if isinstance(value, str) and value.lower() == "all":
        return ALL_LIGHTS
    return cv.int_range(min=1, max=254)(value)


ZenggeLight = zengge_mesh_ns.class_("ZenggeLight", light.LightOutput)

CONFIG_SCHEMA = cv.All(
    light.light_schema(ZenggeLight, light.LightType.RGB).extend(
        {
            cv.GenerateID(CONF_ZENGGE_MESH_ID): cv.use_id(ZenggeMesh),
            cv.Required(CONF_MESH_ADDRESS): _mesh_address,
            cv.Optional(
                CONF_COLD_WHITE_COLOR_TEMPERATURE, default="6500 K"
            ): cv.color_temperature,
            cv.Optional(
                CONF_WARM_WHITE_COLOR_TEMPERATURE, default="2700 K"
            ): cv.color_temperature,
            # The lights fade and correct brightness themselves.
            cv.Optional(CONF_GAMMA_CORRECT, default=1.0): cv.positive_float,
            cv.Optional(
                CONF_DEFAULT_TRANSITION_LENGTH, default="0s"
            ): cv.positive_time_period_milliseconds,
        }
    ),
    light.validate_color_temperature_channels,
)


async def to_code(config):
    var = await light.new_light(config)
    parent = await cg.get_variable(config[CONF_ZENGGE_MESH_ID])
    cg.add(var.set_parent(parent))
    cg.add(var.set_mesh_address(config[CONF_MESH_ADDRESS]))
    cg.add(var.set_cold_white_temperature(config[CONF_COLD_WHITE_COLOR_TEMPERATURE]))
    cg.add(var.set_warm_white_temperature(config[CONF_WARM_WHITE_COLOR_TEMPERATURE]))
    cg.add(parent.register_light(var))
