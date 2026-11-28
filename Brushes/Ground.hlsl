// @dream pass PaintRoad
// @dream pass Sculpt
// state.x = height (centimeters), state.y = road coverage (0 to 1).
// Each pass receives the previous pass's result for this cell.
// Edit either function and apply the file to use it on the next stroke.
float2 PaintRoad(float2 state, DreamBrush brush)
{
    const float opacity = saturate(brush.Weight * brush.Strength);
    if (brush.Mode == 0) state.y = lerp(state.y, 1.0, opacity);
    if (brush.Mode == 1) state.y = lerp(state.y, 0.0, opacity);
    return state;
}

float2 Sculpt(float2 state, DreamBrush brush)
{
    const float amount = brush.Weight * brush.Strength;
    if (brush.Mode == 2) state.x += amount;
    if (brush.Mode == 3) state.x -= amount;
    if (brush.Mode == 4) state.x = lerp(state.x, brush.TargetHeight, saturate(amount));
    return state;
}
