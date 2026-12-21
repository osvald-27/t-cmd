# Usage notes

## Version

```bash
t-cmd -V
t-cmd --version
```

## Two terminals, same machine

Terminal A:

```bash
cd ~/some/project
t-cmd --listen
```

Terminal B:

```bash
t-cmd ~/lab/verify_hosts.txt
```

Terminal A runs the lines in its own shell from the folder you started it in. Terminal B sees the same output live and gets the exit code.

You can use it from a script:

```bash
if t-cmd checks.txt; then echo "all good"; else echo "something failed"; fi
```

## A router in GNS3

Find the console port of the node in GNS3 (it is the number in the Telnet address, for example 5006), then:

```bash
t-cmd 02_CORE-R1.txt -n 5006 -p telnet
```

If characters go missing, raise the pause:

```bash
t-cmd 02_CORE-R1.txt -n 5006 -d 400
```

If the login does not work, see what the console says:

```bash
t-cmd 02_CORE-R1.txt -n 5006 -v
```

## Trying it without a router

```bash
python3 tools/mock_vyos.py 15023 &
t-cmd tests/sample_telnet.txt -n 15023
```

The second line of that file is meant to be flagged, so you will see exit code 1.

## Writing a good command file

1. Put `configure` at the top and `commit`, `save`, `exit` at the end for VyOS.
2. Use comments to explain sections, they are skipped.
3. A line that already exists on the device will be flagged. That is fine, it will not stop the rest.
