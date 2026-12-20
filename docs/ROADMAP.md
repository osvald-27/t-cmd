# Roadmap

## v1.1

1. http transport, with a POST of the command to the device.
2. https transport with TLS, aimed at the VyOS HTTPS API.
3. Per command timeouts, so one slow command can wait longer than the rest.
4. Accept `-ip` with a single dash.

## Later ideas

1. Keep one shell alive in local mode so cd and exported variables carry between lines.
2. A stop on first error switch, for people who want it.
3. SSH transport.
4. Error pattern lists in a file, so other devices than VyOS can be supported without recompiling.

Want to take one? Open an issue first and say so, so two people do not build the same thing.
