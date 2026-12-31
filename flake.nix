{
  description = "MZGram, a fork of Telegram Desktop";

  # A nixos-unstable revision with telegram-desktop 7.4.1, the version in
  # Telegram/build/version. Update it after a rebase onto a newer upstream tag,
  # so that the recipe and the dependencies match the sources.
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/d5cc6833999746cffdfe0598f7bc801a57b887a9";

  outputs =
    { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
      inherit (pkgs) lib;

      versionLine = lib.findFirst (lib.hasPrefix "AppVersionStr ") (throw "AppVersionStr not found in Telegram/build/version") (
        lib.splitString "\n" (builtins.readFile ./Telegram/build/version)
      );
      version = lib.last (lib.filter (s: s != "") (lib.splitString " " (lib.trim versionLine)));

      requireEnv =
        name:
        let
          value = builtins.getEnv name;
        in
        if value != "" then
          value
        else
          throw ''
            ${name} is empty. Export TDESKTOP_API_ID and TDESKTOP_API_HASH
            and build with --impure, see docs/building-nixos.md.
          '';
      apiId = requireEnv "TDESKTOP_API_ID";
      apiHash = requireEnv "TDESKTOP_API_HASH";

      isApiFlag = lib.hasInfix "TDESKTOP_API_";

      mzgram = pkgs.telegram-desktop.override {
        pname = "mzgram";
        unwrapped = pkgs.telegram-desktop.unwrapped.overrideAttrs (previousAttrs: {
          pname = "mzgram-unwrapped";
          inherit version;

          src = self;

          postPatch = (previousAttrs.postPatch or "") + ''
            # The code expects a static Qt. Qt in nixpkgs is shared: the SQLite driver
            # is a module that cannot be linked, Qt loads it at run time.
            sed -i '/^ *Qt6::QSQLiteDriverPlugin$/d; /^qt6_import_plugins(Telegram INCLUDE_BY_TYPE sqldrivers/d' \
              Telegram/CMakeLists.txt
            sed -i '/^Q_IMPORT_PLUGIN(QSQLiteDriverPlugin)$/d' \
              Telegram/SourceFiles/mzgram/mzgram_message_store.cpp
            if grep -rn 'QSQLiteDriverPlugin' Telegram/CMakeLists.txt Telegram/SourceFiles/mzgram; then
              echo "The QSQLiteDriverPlugin setup has changed, update postPatch in flake.nix" >&2
              exit 1
            fi

            # The binary is called MZGram, but the files in lib/xdg refer to Telegram.
            # The files keep their names: org.telegram.desktop is the App ID in the code.
            substituteInPlace lib/xdg/org.telegram.desktop.desktop \
              --replace-fail 'TryExec=Telegram' 'TryExec=MZGram' \
              --replace-fail 'Exec=Telegram -- %U' 'Exec=MZGram -- %U' \
              --replace-fail 'Exec=Telegram -quit' 'Exec=MZGram -quit' \
              --replace-fail 'Name=Telegram' 'Name=MZGram' \
              --replace-fail 'Name=Quit Telegram' 'Name=Quit MZGram'
            substituteInPlace lib/xdg/org.telegram.desktop.service \
              --replace-fail '/Telegram' '/MZGram'
          '';

          cmakeFlags = lib.filter (flag: !isApiFlag flag) previousAttrs.cmakeFlags ++ [
            (lib.cmakeFeature "TDESKTOP_API_ID" apiId)
            (lib.cmakeFeature "TDESKTOP_API_HASH" apiHash)
            (lib.cmakeBool "DESKTOP_APP_DISABLE_AUTOUPDATE" true)
          ];

          meta = previousAttrs.meta // {
            description = "MZGram, a fork of Telegram Desktop";
            homepage = "https://github.com/dmytrokurochkin/MZGram-Desktop";
            changelog = "https://github.com/dmytrokurochkin/MZGram-Desktop/releases";
            mainProgram = "MZGram";
            maintainers = [ ];
          };
        });
      };
    in
    {
      packages.${system} = {
        default = mzgram;
        inherit mzgram;
        unwrapped = mzgram.unwrapped;
      };
    };
}
