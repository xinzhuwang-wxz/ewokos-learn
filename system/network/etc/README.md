# Local network credentials

To enable `sshd`, place a compatible 2048-bit RSA private-key DER at `system/network/etc/ssh_host_rsa_key.der` in the local source tree and set its mode to `0600` before building. The path is ignored and must never be committed or included in a source snapshot. Without a locally injected key, `sshd` does not start; other system services are unaffected.
