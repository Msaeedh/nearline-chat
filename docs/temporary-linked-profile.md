# Temporary profile from a linked PC

On a linked phone, the profile uses the PC's verified name and public profile photo while Nearline has a fresh authenticated local route to that PC. The phone labels it as temporary. The phone's saved profile is independent: changes made to its local profile editor are retained for offline use, and its own name and photo return when the PC disconnects or Nearby is turned off. This doesn't unpair the devices.

Changes to the PC's name or photo appear on the connected phone and are advertised through ordinary Nearby discovery and authenticated avatar updates. This doesn't change either installation's device ID or certificate. Name and photo updates from discovery alone never establish an account link. A removed or unverifiable pairing cannot provide a profile. If multiple PCs were linked beforehand, the remembered profile owner is preferred; a different PC is not substituted merely because the owner is offline.

Editing the phone's saved profile does not overwrite the PC's profile. No permanent merge or bidirectional shared-profile editing is part of this behavior. If both devices are already using their own names/photos, the PC's is the one temporarily used on the phone.
