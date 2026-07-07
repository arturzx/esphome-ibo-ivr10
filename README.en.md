# IBO IVR-10 (and other brands of OEM Wasinex VFA-10 VFDs) for ESPHome

Language: [Polski](README.md) | English

![Dashboard IBO IVR-10](docs/images/screenshot.png)

Compatible devices, for example some OEM variants from the Wasinex VFA-10 family, may be supplied in two RS485 communication variants: with the public Modbus protocol or with the internal pump group protocol. This component is intended for reading parameters from a device running group-mode firmware and works by impersonating an additional pump in the group.

The component exposes basic operating information from the IBO IVR-10 pump inverter and compatible OEM variants using the same group protocol in Home Assistant.

This is a monitoring component. It is not intended for full inverter control.

## Hardware

A RS485 transceiver connected to an ESP UART is required to connect the inverter. Connect the inverter RS485 lines to the RS485 side of the transceiver, and connect the TTL/UART side of the transceiver to the ESP TX/RX pins.

Do not connect the inverter RS485 bus directly to ESP UART pins. RS485 uses different signalling and electrical levels than TTL/CMOS UART, and connecting it directly may damage the devices.

If your ESP board already has a built-in RS485 interface, use its UART pins according to the board documentation.

## Requirements

The inverter must be configured for group operation in the layout expected by the component:

- main inverter address: `P022 = 1`,
- rotation: `P023 = 0`,
- number of pumps in the group: `P024 = 2`,
- the ESP acts as the second pump / auxiliary group device.

If the inverter is configured differently, the component may not communicate correctly.

## ESPHome configuration

Example configuration:

```yaml
external_components:
  - source:
      type: git
      url: https://github.com/arturzx/esphome-ibo-ivr10.git
      ref: master
    components: [ibo_ivr10]

uart:
  - id: rs485_uart
    tx_pin: GPIO17
    rx_pin: GPIO18
    baud_rate: 9600
    stop_bits: 1
    data_bits: 8
    parity: NONE

ibo_ivr10:
  id: ivr10
  uart_id: rs485_uart

  connectivity:
    name: "Connectivity"

  pressure:
    name: "Pressure"

  pressure_setpoint:
    name: "Pressure Setpoint"

  pressure_deviation:
    name: "Pressure Deviation"

  running:
    name: "Running"

  saturated:
    name: "Saturated"

  regulator_output:
    name: "Regulator Output"

  frequency:
    name: "Frequency"

  state:
    name: "State"
```

## Home Assistant entities

### Connectivity

Shows whether the main inverter is present on the bus.

State `on` means that the ESP sees valid communication from the inverter. State `off` means no communication or lost communication.

### Pressure

Current pressure reported by the inverter.

Unit: `bar`.

### Pressure Setpoint

Pressure setpoint reported by the inverter.

Unit: `bar`.

This value is read-only. Change the setpoint from the inverter panel.

### Pressure Deviation

Difference between the setpoint and the current pressure:

```text
Pressure Deviation = Pressure Setpoint - Pressure
```

A positive value means the pressure is below the setpoint. A value close to zero means the pressure is close to the requested value.

### Running

Shows that the inverter is running according to the group communication.

### Saturated

Shows that the inverter reports high demand / saturation. In practice, this means that one pump may not be enough to maintain pressure or that the regulator is operating in the upper range.

### Regulator Output

Regulator output value reported by the inverter.

This is a diagnostic entity. It may exceed the typical maximum operating frequency because it represents regulator demand, not always the actual drive frequency.

### Frequency

Inverter operating frequency.

Unit: `Hz`.

During normal operation it should match the frequency shown on the inverter display.

### State

Inverter operating state:

- `idle` — the inverter is not running,
- `running` — the inverter is running,
- `stopping` — the inverter is transitioning from running to stopped.

## Startup behavior

After startup, the component listens for communication from the inverter. If the inverter is already active on the bus, the component joins the communication and starts publishing entities.

If the inverter is in standalone mode and does not transmit group frames, the component may try to wake it into group mode. For this it uses the last known `Pressure Setpoint` stored in ESP memory.

If the ESP does not yet know the setpoint, it will not wake the inverter, to avoid accidentally changing the value shown on the inverter. In this case, run the inverter first so that the component can read and store the current setpoint.

## Important limitations

The component does not read all inverter parameters. It does not expose, among others:

- motor current,
- input voltage,
- temperature,
- error codes,
- full internal inverter status,
- information whether the `STOP` button was pressed manually.

The `idle` state only means that the inverter does not report active operation in group communication. It is not always possible to distinguish normal idle from a manual stop using the `STOP` button.

## Updating the component

After replacing files in `components/ibo_ivr10`, compile and upload the ESPHome configuration again.

In Home Assistant, after changing an entity type or name, you may need to remove the old entity from the entity registry or reload the ESPHome integration.
