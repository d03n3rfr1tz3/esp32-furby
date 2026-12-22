# Commissioning

From a bare board to a working Furby, in an order in which nothing can break. The motor stays
locked until the pins have been verified, and every unwired part is simply switched off.

## 1. Flash it

```sh
cp firmware/config.example.h firmware/config.h   # WiFi, admin password, MQTT broker
pio run --project-dir firmware --target upload --target monitor
```

The first flash needs USB. The serial console reports the version, the flash size — at least 4 MB
are required — and every problem it finds in the configuration.

Once the device is online, updates go over the air:

```sh
pio run --project-dir firmware --target upload --upload-port d03n3rFurby.local \
  --upload-flags=--auth=<FURBY_ADMIN_PASSWORD>
```

**When something goes wrong:** four starts in a row that do not survive their first minute lead to
safe mode, which brings up nothing but the network and the update service. An updated image that
never reaches the network is rolled back by the bootloader at the next reset.
