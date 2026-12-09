#pragma once

#include <QString>

namespace NearlineDiagnostics {

// Public support codes: keep assigned values unchanged across releases.
// Pairing reserves 1101–1199.
enum class Code : int {
    FileOpen = 1201,
    OfflineOutboxUnavailable = 1202,
    OfflineCopyFailed = 1203,
    OfflineCopyMissing = 1204,
    InvalidDownloadFolder = 1205,
    DownloadFolderNotWritable = 1206,
    AndroidFolderAccessNotSaved = 1207,
    DownloadExportFailed = 1208,
    SaveAsCopyFailed = 1209,
    DownloadDeleteFailed = 1210,
    TransferTimedOut = 1211,
    TransferDisconnected = 1212,
    TransferSocketFailure = 1213,
    TransferRouteUnavailable = 1214,
    TransferRouteUnverified = 1215,
    TransferStartFailed = 1216,
    TransferUpdateFailed = 1217,
    TransferDestinationUnavailable = 1218,
    TransferControlPeerUnavailable = 1219,
    TransferControlNotConfirmed = 1220,
    TransferSourceReadFailed = 1221,
    TransferDataBeforeApproval = 1222,
    TransferRequestInvalid = 1223,
    TransferMessageInvalid = 1224,
    RecipientSaveFailed = 1225,
    TransferSourceChanged = 1226,
    TransferUnknown = 1227,
    TransferOutputCommitFailed = 1228,
    TransferOutputWriteFailed = 1229,
    TransferOfferReadFailed = 1230,
    SharedDownloadStartFailed = 1231,
    AndroidLockPermissionRequired = 1301,
    ExtendedDisplayMissing = 1302,
    WiredWakeAdapterNotSaved = 1303,
    DeviceLockNotConfirmed = 1304,
    DeviceLockSessionEnded = 1305,
    LinkedDeviceRequired = 1306,
    ExtendedDisplayShareFailed = 1307,
    WakeRequiresVerifiedLink = 1308,
    SavedWakeNetworkRequired = 1309,
    LinkedDeviceNotAccepting = 1310,
    AndroidPlaybackRequirements = 1311,
    DeviceLockNotAccepted = 1312,
    ExtendedDisplayDisconnected = 1313,
    PlaybackFormatUnsupported = 1314,
    LinkedFolderUnavailable = 1315,
    LinkedFolderLostDuringTransfer = 1316,
    LinkedDownloadWouldOverwrite = 1317,
    LocalRoomInviteIncomplete = 1401,
    LocalRoomInviteKeyMismatch = 1402,
    SavedLocalRoomHostUnavailable = 1403,
    RoomInviteIncomplete = 1404,
    RoomAlreadyJoinedWithOtherKey = 1405,
    RoomJoinLimitReached = 1406,
    LocalRoomNotConfirmed = 1407,
    LocalRoomInviteRejected = 1408,
    LocalRoomHostUnreachable = 1409,
    LocalRoomHostTimedOut = 1410,
    RoomRelayAddressRequired = 1411,
    RoomCreateLimitReached = 1412,
    RoomRelayResponseOversize = 1413,
    RoomRelayCreationUnsupported = 1414,
    RoomRelayRateLimited = 1415,
    RoomRelayRedirected = 1416,
    RoomRelayCertificateRejected = 1417,
    RoomRelayCreateFailed = 1418,
    RoomRelayInviteInvalid = 1419,
    LocalRoomRemoved = 1420,
};

inline QString withCode(Code code, const QString &message) {
    return message + QStringLiteral(" [NL-%1]").arg(static_cast<int>(code));
}

} // namespace NearlineDiagnostics
