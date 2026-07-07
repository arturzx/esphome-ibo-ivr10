import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor, sensor, text_sensor, uart
from esphome.const import CONF_ID

# Keep unit/device/state class literals local for ESPHome version compatibility.
# Some recent ESPHome builds no longer export UNIT_BAR from esphome.const.
DEVICE_CLASS_PRESSURE = "pressure"
STATE_CLASS_MEASUREMENT = "measurement"
ENTITY_CATEGORY_DIAGNOSTIC = "diagnostic"
DEVICE_CLASS_CONNECTIVITY = "connectivity"
UNIT_BAR = "bar"
UNIT_HERTZ = "Hz"

DEPENDENCIES = ["uart"]
AUTO_LOAD = ["sensor", "binary_sensor", "text_sensor"]

CONF_CONNECTIVITY = "connectivity"
CONF_PRESSURE = "pressure"
CONF_PRESSURE_SETPOINT = "pressure_setpoint"
CONF_PRESSURE_DEVIATION = "pressure_deviation"
CONF_RUNNING = "running"
CONF_SATURATED = "saturated"
CONF_REGULATOR_OUTPUT = "regulator_output"
CONF_FREQUENCY = "frequency"
CONF_STATE = "state"

ibo_ivr10_ns = cg.esphome_ns.namespace("ibo_ivr10")
IBOIVR10Component = ibo_ivr10_ns.class_(
    "IBOIVR10Component", cg.Component, uart.UARTDevice
)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(IBOIVR10Component),
            cv.Optional(CONF_CONNECTIVITY): binary_sensor.binary_sensor_schema(
                device_class=DEVICE_CLASS_CONNECTIVITY,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional(CONF_PRESSURE): sensor.sensor_schema(
                unit_of_measurement=UNIT_BAR,
                accuracy_decimals=1,
                device_class=DEVICE_CLASS_PRESSURE,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_PRESSURE_SETPOINT): sensor.sensor_schema(
                unit_of_measurement=UNIT_BAR,
                accuracy_decimals=1,
                device_class=DEVICE_CLASS_PRESSURE,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_PRESSURE_DEVIATION): sensor.sensor_schema(
                unit_of_measurement=UNIT_BAR,
                accuracy_decimals=1,
                device_class=DEVICE_CLASS_PRESSURE,
                state_class=STATE_CLASS_MEASUREMENT,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional(CONF_RUNNING): binary_sensor.binary_sensor_schema(),
            cv.Optional(CONF_SATURATED): binary_sensor.binary_sensor_schema(
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional(CONF_REGULATOR_OUTPUT): sensor.sensor_schema(
                accuracy_decimals=1,
                state_class=STATE_CLASS_MEASUREMENT,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional(CONF_FREQUENCY): sensor.sensor_schema(
                unit_of_measurement=UNIT_HERTZ,
                accuracy_decimals=1,
                state_class=STATE_CLASS_MEASUREMENT,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional(CONF_STATE): text_sensor.text_sensor_schema(),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(uart.UART_DEVICE_SCHEMA)
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    if CONF_CONNECTIVITY in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_CONNECTIVITY])
        cg.add(var.set_connectivity_binary_sensor(sens))

    if CONF_PRESSURE in config:
        sens = await sensor.new_sensor(config[CONF_PRESSURE])
        cg.add(var.set_pressure_sensor(sens))

    if CONF_PRESSURE_SETPOINT in config:
        sens = await sensor.new_sensor(config[CONF_PRESSURE_SETPOINT])
        cg.add(var.set_pressure_setpoint_sensor(sens))

    if CONF_PRESSURE_DEVIATION in config:
        sens = await sensor.new_sensor(config[CONF_PRESSURE_DEVIATION])
        cg.add(var.set_pressure_deviation_sensor(sens))

    if CONF_RUNNING in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_RUNNING])
        cg.add(var.set_running_binary_sensor(sens))

    if CONF_SATURATED in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_SATURATED])
        cg.add(var.set_saturated_binary_sensor(sens))

    if CONF_REGULATOR_OUTPUT in config:
        sens = await sensor.new_sensor(config[CONF_REGULATOR_OUTPUT])
        cg.add(var.set_regulator_output_sensor(sens))

    if CONF_FREQUENCY in config:
        sens = await sensor.new_sensor(config[CONF_FREQUENCY])
        cg.add(var.set_frequency_sensor(sens))

    if CONF_STATE in config:
        sens = await text_sensor.new_text_sensor(config[CONF_STATE])
        cg.add(var.set_state_text_sensor(sens))
