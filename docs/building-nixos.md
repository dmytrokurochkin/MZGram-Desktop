# Building on NixOS

The flake in the repository root builds MZGram for x86_64 Linux, based on the `telegram-desktop` package from nixpkgs.

Get your own `api_id` and `api_hash` at https://my.telegram.org/apps and export them:

    export TDESKTOP_API_ID=<your api_id>
    export TDESKTOP_API_HASH=<your api_hash>

Build straight from GitHub. `--impure` lets the flake read these variables:

    nix build --impure -L "git+https://github.com/dmytrokurochkin/MZGram-Desktop?ref=mzgram&submodules=1&shallow=1"

The first build is long, about an hour on a 6-core CPU, and needs a lot of memory. If it runs out, add `--cores 4`.

Run it:

    ./result/bin/MZGram

The credentials end up in the binary and in the world-readable `/nix/store`, so do not share the result.
