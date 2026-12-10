//
//  RealtimeCameraRatio.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

namespace Xmax.SDK;

/// <summary>Camera aspect ratios resolved using the selected realtime model.</summary>
public enum RealtimeCameraRatio
{
    /// <summary>16:9 output.</summary>
    Ratio16x9 = 1,
    /// <summary>9:16 output.</summary>
    Ratio9x16 = 2,
    /// <summary>1:1 output.</summary>
    Ratio1x1 = 3,
    /// <summary>3:4 output.</summary>
    Ratio3x4 = 4,
    /// <summary>4:3 output.</summary>
    Ratio4x3 = 5
}
