#!/usr/bin/env bash
# Run in the pinned IDF image, with a read-only key and only the checked application or native app.
set -euo pipefail
umask 077
key=${1:?signing key}
app=${2:?unsigned app}
out=${3:?output}
digest=$(openssl pkey -in "$key" -pubout -outform DER | sha256sum)
if [[ $digest == ad81bb60d2b0428e64da51fbe748c33053bc16ff7191c5078acc75ed95adc66b* ]]; then
    echo 'Refusing the public SDK development key' >&2
    exit 1
fi
trap 'rm -f "$out.tmp"' EXIT
espsecure sign-data --version 2 --keyfile "$key" --output "$out.tmp" "$app"
espsecure verify-signature --version 2 --keyfile "$key" "$out.tmp"
if (( $(stat -c %s "$out.tmp") > 4194304 )); then
    echo 'Signed image exceeds the 4 MiB slot' >&2
    exit 1
fi
mv "$out.tmp" "$out"
