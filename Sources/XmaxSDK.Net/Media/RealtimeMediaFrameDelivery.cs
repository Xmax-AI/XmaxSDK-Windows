namespace Xmax.SDK;

/// <summary>When result frames are delivered to the application.</summary>
public enum RealtimeMediaFrameDelivery
{
    /// <summary>Receiver time, before scheduling. Useful for recording and analysis.</summary>
    Immediate = 0,
    /// <summary>Due frames on the host playback clock. Audio precedes monitor gain, even when muted.</summary>
    Playback = 1
}
