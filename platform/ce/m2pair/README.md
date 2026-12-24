# m2pair (device)

M2 test: the Media Center PC finds the device, pairs with it and sends its RDP credentials. It is the
device version of `platform/win32/m2pair`; everything but the window is the same code.

## Build
Open `m2pair.sln` in Visual Studio 2008 with the `RaspiCE_Pi2` SDK installed and build **Release**.

## Prepare
1. Make the identity and install `ca.cer` and `ca.crl` on the PC, as described in
   `platform/win32/m2pair/README.md`.
2. Copy to one folder on the device: `m2pair.exe` and, from `tools\certs`, only `device.ini`,
   `device.cer` and `device.key`. With `host.ini` as well, it counts as already paired.
3. Optional: copy `m1rdp.exe` there too. It is started once the credentials arrive. An `m1rdp.ini` in
   that folder is overwritten.

## Run
1. Stop SoftSled2 and the desktop `m2pair`. If the PC already has this extender, remove it there
   (Settings, Extenders).
2. Run `m2pair.exe` and type the setup key in Media Center: Settings, Extenders, Add Extender.

The window and `m2pair.log` show the same lines as the desktop version. Later runs use the stored
`host.ini` and wait for new credentials; `m2pair.exe -pair` pairs again.

The folder then holds a private key and a password: delete it from the card after testing. The log holds
neither, nor the setup key, but it does contain the PC's address, ID and the user name.
