# Bundled reference data

The canonical datasets and transit registry are versioned here and staged into the
application at build time. There is no generated copy and no catalog-generation
dependency.

- Edit `transit-feeds.json` directly when admitting a provider. Retain its license,
  attribution, HTTPS endpoint, center and radius. Do not enable a source without
  compatible terms. The native transit tests validate the registry.
- Update the datacenter, dam and cable snapshots only with licensed source data.
  Retain each resource directory's README, source attribution and extraction
  provenance. The reference-layer tests cover admission and loaded geometry.
- `terrain-attribution.md` records the attribution required by the Mapzen terrain
  data providers. It is bundled with the generated credits.
- `mmsi-mids.json` maps MMSI registration prefixes to flag states for the AIS
  vessel inspector (ITU Radio Regulations Appendix 43 assignments, from public
  listings cross-checked against e-navigation.nl; see the file's `source` field).
  It is a display aid, not an authoritative registry; AIS never transmits a flag.

Build and test scripts live one directory above. No Node.js installation is needed
to maintain, test or build the application.
