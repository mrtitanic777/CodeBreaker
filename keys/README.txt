Put your own key files in this folder. CodeBreaker comes with no private keys.

devkit_private.key
    The Xbox 360 devkit private key, for signing devkit XEX files: the private exponent as 256 bytes, most significant
    byte first. CodeBreaker checks that it is the right key before it uses it.

You don't need a key to open or convert Xbox 360 files. docs\xbox360\formats.md says what signing needs.
To keep your keys somewhere else, name that folder in the setting xbox360_keys.

Keep private keys to yourself. Git ignores everything in this folder except this file, and all *.key files.
