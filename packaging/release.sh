#!/bin/sh
# Builds the Linux packages a release carries, into dist/, with only Docker (packaging/linux/Dockerfile.release):
#
#   synapsys-client_VERSION_amd64.deb                   Debian 13 and newer, with calls
#   SynapSYS_Client-VERSION-linux-x86_64.tar.gz         glibc systems, with calls
#   SynapSYS_Client-VERSION-linux-musl-x86_64.tar.gz    musl systems (Alpine, Chimera), without calls
#
# The Windows installer is built on Windows (packaging/windows/build-release.cmd). One after the other, as each
# needs much memory; JOBS in the environment caps the parallel jobs of each. From anywhere in the tree:
#
#   packaging/release.sh [VERSION]      (the project's version if left out)

set -eu
cd "$(dirname "$0")/.."

project=$(sed -n 's/^[[:space:]]*VERSION \([0-9][0-9.]*\)$/\1/p' CMakeLists.txt | head -n 1)
version=${1:-$project}
dist=dist

rm -rf "$dist"
for libc in glibc musl; do
    docker build -f packaging/linux/Dockerfile.release --target "$libc-packages" --build-arg "JOBS=${JOBS:-}" \
        --output "type=local,dest=$dist" .
done

# The packages are named for the project's version; a nightly's names say which nightly.
if [ "$version" != "$project" ]; then
    for file in "$dist"/*; do
        renamed=$(basename "$file" | sed "s/-$project-/-$version-/; s/_${project}_/_${version}_/")
        mv "$file" "$dist/$renamed"
    done
fi
ls -l "$dist"
