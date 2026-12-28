# Publishing updates
Publish a stable GitHub release in 40469420/aimer-sense tagged vMAJOR.MINOR.PATCH. Keep the Windows ProductName Aimer Sense and ProductVersion equal to the numeric tag. Update the header version, UI and log strings, WinHTTP user agent and version resource before building.

Attach the raw Windows x64 aimer-sense.dll in addition to the installation ZIP. The updater requires the GitHub asset SHA-256 digest and exact repository download URL. ZIP-only releases offer a manual download. The digest is supplied by the same trusted GitHub repository, not an independent publisher signature.

The initial installation of 1.0.1 is manual. Isolated portable OBS tests used a simulated 1.0.2 release for installation and bad-digest checks. The production build passed UI startup, docking and shutdown checks. A real published update has not been installed.
