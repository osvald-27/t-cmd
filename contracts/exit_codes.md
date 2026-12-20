# Exit codes

These match the TCMD_ERR macros in `include/tcmd.h`. If you add one, add it in both places.

| Code | Macro | Meaning |
|------|-------|---------|
| 0 | TCMD_OK | everything worked |
| 1 | TCMD_ERR_BATCH_FAILED | the batch ran to the end but at least one line failed or was flagged |
| 2 | TCMD_ERR_ARGS | bad command line |
| 3 | TCMD_ERR_IO | file could not be opened or read |
| 4 | TCMD_ERR_IPC | no worker to talk to, worker already running, or the worker died mid batch |
| 5 | TCMD_ERR_NET | could not resolve, connect or send to the network device |
| 6 | TCMD_ERR_AUTH | login to the device failed |
| 7 | TCMD_ERR_PROTO_UNSUPPORTED | protocol unknown, or registered but not built yet |

Rule: code 1 is the only code that means "we ran everything and some lines failed". All the others mean the batch did not run properly.
