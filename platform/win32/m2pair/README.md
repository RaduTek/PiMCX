# m2pair

M2 test on the desktop: pairs with a real Media Center PC and receives the RDP credentials, with the
code that the device will run.

## Prepare
1. `powershell -ExecutionPolicy Bypass -File tools\make-certs.ps1` creates the extender's identity in
   `tools\certs`. Git ignores that folder. It holds private keys and later a password: keep it private.
2. On the Media Center PC, run as administrator in that folder (over the network, or with `ca.cer` and
   `ca.crl` copied): `certutil -addstore Root ca.cer` and `certutil -addstore CA ca.crl`. An
   administrator prompt may not see mapped drives; use the `\\server\share` path then.
3. `platform\win32\m2pair\build.bat` builds `%TEMP%\pimcx-m2pair\m2pair.exe`.

Installing `ca.cer` as a root makes the PC trust every certificate made with `ca-key.pem`. Keep that
file safe. To undo it, delete "PiMCX private CA" from both stores with `certlm.msc` or `mmc`.

## Run
Close SoftSled2 (it uses the same port; "Winsock error 10048" means the port is taken), run `%TEMP%\pimcx-m2pair\m2pair.exe` from the repository's root and type its setup key in Media Center: Settings, Extenders, Add
Extender. If the PC has several network adapters, choose one with `-addr`. Allow it in the firewall.

| Line | Meaning |
|---|---|
| `GET ...`, `POST ...` | A request from the PC and the result. None at all: the PC does not find or reach us |
| `*** PAIRED` | Trust is established; stored in `host.ini` |
| `*** CREDENTIALS received` | M2 works; address, user and password are in `m1rdp.ini`, ready for `m1rdp` |
| `*** pairing FAILED` | With the reason; a new setup key follows |

Later runs only wait for new credentials; `-pair` pairs again.
