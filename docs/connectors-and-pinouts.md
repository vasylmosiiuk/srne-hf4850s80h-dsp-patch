# Communication Ports, Connector Locations & Pinouts

Clean-room hardware wiring reference for the **SRNE HF4850S80-H** (and HF-series siblings / ODM rebrands).

> **Why the vendor PDF manual is linked instead of committed:** To keep this repository 100% copyright-clean and lightweight, the manufacturer's PDF manual is not redistributed in Git. You can download SRNE's official HF-series user manual directly from SRNE Solar:
> [SRNE HF-Series HV 3–5 kW User Manual (PDF, srnesolar.com)](https://www.srnesolar.com/userfiles/files/2025/03/11/HFseries-HV%20_3-5kW_S_solar%20charger%20inverter_manual_2.0.pdf)

---

## 1. Bottom Panel Connector Layout (Overview)

On the **SRNE HF4850S80-H**, all power terminals and low-voltage communication ports are located along the **bottom edge** of the enclosure (facing the front LCD panel):

```text
+------------------------------------------------------------------------------+
|                        SRNE HF4850S80-H (Front View)                         |
|                       [ LCD Screen + 3 LEDs + Keys ]                         |
+------------------------------------------------------------------------------+
  Bottom edge (left to right — exact spacing varies slightly by case revision):

   [ AC IN ]  [ AC OUT ]   (GND)   [ Comms Bay ]   [ ON/OFF ]  [ BAT -/+ ] [ PV -/+ ]
                                         |
            +----------------------------+----------------------------+
            |  Low-voltage communication bay (check silkscreen!):     |
            |                                                         |
            |  [ USB-B ]     [ RS485-1 ]   [ RS485-2 / CAN ]  [ NC N NO ]
            |  (CH340T)      (PC / WiFi)     (Battery BMS)    (Dry Node)
            +---------------------------------------------------------+
```

> **Variant Check:** Smaller HF models (e.g., `HF2430S60-100`) or third-party ODM rebrands may expose a single combined `RS485/CAN` RJ45 jack, an `RS232` RJ45/DB9 jack, or only `USB-B` (`CH340T`) + `RS485`. Always check the silkscreen labels next to each connector before plugging in a cable.

---

## 2. Host / Dump / Flash Port (`SCIA` — `9600 8N1`, Slave `1`)

Use **either** the **`RS485-1` (PC / Wi-Fi)** RJ45 port with a USB-to-RS485 adapter **or** the onboard **`USB-B` (`CH340T`)** port (or `RS232` on RS232-equipped ODM units) to run `tools/srne_dump.py` and `tools/srne_flash.py`. All three connect internally to the same `TMS320F28069` **`SCIA`** UART (`9600 8N1`).

### `RS485-1` (RJ45) Pinout

Looking at an RJ45 plug (gold contacts facing up, locking tab down, pins **1 → 8 left to right**):

| RJ45 Pin | T568B Wire Color | Signal | Notes |
|---:|---|---|---|
| **1** | White / Orange | **`+5 V` DC out** | Supplies power to SRNE Wi-Fi / BLE dongles — **DO NOT connect to USB-RS485 adapter or short to GND!** |
| **2** | Orange | **`GND`** | Signal ground (optional/recommended reference for isolated adapters) |
| 3 | White / Green | NC | Unused |
| 4 | Blue | NC | Unused |
| 5 | White / Blue | `CAN-H` *(if single combo jack)* | Unused on dedicated `RS485-1` |
| 6 | Green | `CAN-L` *(if single combo jack)* | Unused on dedicated `RS485-1` |
| **7** | White / Brown | **`RS485-A` (`D+`)** | Connect to USB-RS485 adapter `A` / `D+` |
| **8** | Brown | **`RS485-B` (`D-`)** | Connect to USB-RS485 adapter `B` / `D-` |

> **Warning — Pin 1 (`+5 V`):** Never plug a standard straight-through Ethernet cable directly into a PC Ethernet port or an RS485 adapter that ties Pin 1 to another signal. Only wire **Pin 7 (`A`)**, **Pin 8 (`B`)**, and optionally **Pin 2 (`GND`)**.

### Onboard `USB-B` Port (`CH340T`)
- Standard USB Type-A to USB Type-B cable (printer cable).
- Uses a **WCH `CH340T`** USB-to-UART chip (`9600 8N1`, Slave ID `1`).
- Linux and macOS include built-in drivers (`/dev/ttyUSB0` or `/dev/cu.wchusbserial*`); Windows requires the WCH `CH340` driver (`COMx`).

---

## 3. Battery BMS Port (`RS485-2 / CAN` — `SCIB` `9600 8N1` & `eCAN-A`)

Used by the `V6.17` patch (and stock `V6.66`) when **Menu 32 = `485`** (and **Menu 33 = `3`/`PYL`** for Pylontech ASCII or **`9`/`JKB`** for native JK BMS RS485 Modbus).

### `RS485-2 / CAN` (RJ45) Pinout

| RJ45 Pin | T568B Wire Color | Signal | Notes |
|---:|---|---|---|
| 1 | White / Orange | `+5 V` / NC | **Leave unconnected** when wiring to a BMS! |
| **2** | Orange | **`GND`** | Common reference (optional; check isolation) |
| 3 | White / Green | NC | Unused |
| 4 | Blue | NC | Unused |
| **5** | White / Blue | **`CAN-H`** | `eCAN-A` (stock `V6.66`; not used by `V6.17` `SCIB` patch) |
| **6** | Green | **`CAN-L`** | `eCAN-A` (stock `V6.66`; not used by `V6.17` `SCIB` patch) |
| **7** | White / Brown | **`RS485-A2` (`D+`)** | `SCIB` BMS `A` (`GPIO18/19`, `GPIO27` DE/RE) |
| **8** | Brown | **`RS485-B2` (`D-`)** | `SCIB` BMS `B` |

### Tested Cable Wiring #1: SRNE `RS485-2` ↔ Black JK-B\* Series (`JK-B1A24S15P`) + Official JK BMS RS485 Adapter

Non-inverter ("black") JK-B\* BMS units do not have an onboard RJ45 RS485 transceiver and often lack a `9600 bps` Pylontech protocol in their stock BMS firmware. Connect the **official JK BMS RS485 adapter** (plugged into the BMS's 4-pin `RS485` / `GPS` port) directly to the inverter's `RS485-2` RJ45 jack:

| Signal | SRNE `RS485-2` (RJ45) | Official JK BMS RS485 Adapter |
|---|---|---|
| **`RS485-A` (`D+`)** | **Pin 7** (White/Brown) | **`A` (`D+`)** |
| **`RS485-B` (`D-`)** | **Pin 8** (Brown) | **`B` (`D-`)** |
| **`GND`** *(optional)* | **Pin 2** (Orange) | **`GND`** |

- Leave **Pin 1 (`+5 V`)** on the SRNE `RS485-2` jack unconnected (the JK RS485 adapter is powered by the BMS).
- Configure the JK BMS app to **RS485 Protocol `013`** (*JK BMS RS485 Modbus V1.0 / V1.1*, `9600 8N1`), **Device Address `1`**, and set the inverter to **Menu 32 = `485`**, **Menu 33 = `JKB` (`9`)**.

### Cable Wiring #2: SRNE `RS485-2` ↔ JK BMS PB Series (`RS485-1` RJ45)

| Signal | SRNE `RS485-2` (RJ45) | JK BMS PB `RS485-1` (RJ45) |
|---|---|---|
| **`RS485-A` (`D+`)** | **Pin 7** (White/Brown) | **Pin 2** (or Pin 7) |
| **`RS485-B` (`D-`)** | **Pin 8** (Brown) | **Pin 1** (or Pin 8) |
| **`GND`** *(optional)* | **Pin 2** (Orange) | **Pin 3** (or Pin 6) |

- **Native JK BMS (`JKB`):** Set JK PB DIP address to `1` (`SW1 = ON`, `SW2..4 = OFF`), set `UART1` / `RS485-1` to **Modbus `9600 8N1` (Protocol `013`)**, and on the inverter set **Menu 32 = `485`**, **Menu 33 = `JKB` (`9`)**.
- **Pylontech (`PYL`):** Set BMS `RS485-1` to **Pylontech RS485 (`9600 8N1`, Protocol `014`)**, and on the inverter set **Menu 32 = `485`**, **Menu 33 = `PYL` (`3`)**.

---

## 4. Dry-Contact Relay Terminal (`Dry Node`, `Menus 39..42`)

3-pin removable screw terminal block on the bottom communication bay:

```text
  [ NC ]   [ N (COM) ]   [ NO ]
```

- **Relay OFF (de-energized / default boot state):** `NC`–`N` **closed**, `NO`–`N` **open**.
- **Relay ON (energized):** `NO`–`N` **closed**, `NC`–`N` **open**.
- **Contact Rating (resistive loads):** `125 VAC / 1 A`, `230 VAC / 1 A`, or `30 VDC / 1 A` max. Drive an external contactor/SSR for heavier loads (e.g., water heater, dump load, or generator starter).
- In the `V6.17` patch, this relay is controlled by **Menus `39..42`** / Modbus registers `0xE216..0xE21A` (`STD`, `CUR`, `PWR`, `SOC`, `PV`, `GRD`, `MAN`, `TMP`) — see [`dry-contact-relay.md`](./dry-contact-relay.md) and [`patch-architecture.md`](./patch-architecture.md).
