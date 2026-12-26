//
//  AsyncCommand.cs
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

using System.Windows.Input;

namespace XLab.Shared.ViewModels;

/// <summary>
/// Adapts an asynchronous operation to a UI command.
/// </summary>
/// <param name="action">The operation to run.</param>
/// <param name="canExecute">An optional predicate evaluated before execution.</param>
internal sealed class AsyncCommand(
    Func<Task> action,
    Func<bool>? canExecute = null
) : ICommand
{
    /// <summary>
    /// Occurs when the UI should reevaluate command availability.
    /// </summary>
    public event EventHandler? CanExecuteChanged;

    /// <summary>
    /// Checks whether the operation can currently run.
    /// </summary>
    /// <param name="parameter">The unused command parameter.</param>
    /// <returns>True when no predicate was supplied or the predicate allows execution.</returns>
    public bool CanExecute(
        object? parameter
    ) => canExecute?.Invoke() ?? true;

    /// <summary>
    /// Runs the operation if it is currently available.
    /// </summary>
    /// <param name="parameter">The command parameter passed to the availability check.</param>
    public async void Execute(
        object? parameter
    )
    {
        if (CanExecute(parameter))
            await action();
    }

    /// <summary>
    /// Requests a new availability check from bound controls.
    /// </summary>
    internal void Refresh() => CanExecuteChanged?.Invoke(
        this,
        EventArgs.Empty
    );
}
