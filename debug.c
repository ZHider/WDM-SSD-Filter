/*++
Module Name: debug.c
Abstract: Debug output helpers — property/descriptor dump functions.
--*/

#include "Driver.h"

PCSTR DebugPropertyIdToString(_In_ STORAGE_PROPERTY_ID Id)
{
    switch (Id) {
    case StorageDeviceProperty:              return "StorageDeviceProperty";
    case StorageAdapterProperty:             return "StorageAdapterProperty";
    case StorageDeviceIdProperty:            return "StorageDeviceIdProperty";
    case StorageDeviceUniqueIdProperty:      return "StorageDeviceUniqueIdProperty";
    case StorageDeviceWriteCacheProperty:    return "StorageDeviceWriteCacheProperty";
    case StorageMiniportProperty:            return "StorageMiniportProperty";
    case StorageAccessAlignmentProperty:     return "StorageAccessAlignmentProperty";
    case StorageDeviceSeekPenaltyProperty:   return "StorageDeviceSeekPenaltyProperty";
    case StorageDeviceTrimProperty:          return "StorageDeviceTrimProperty";
    case StorageDeviceWriteAggregationProperty: return "StorageDeviceWriteAggregationProperty";
    case StorageDeviceDeviceTelemetryProperty:  return "StorageDeviceDeviceTelemetryProperty";
    default:                                 return "Unknown";
    }
}

