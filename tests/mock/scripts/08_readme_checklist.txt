# The README's on-calculator checklist, key for key. Compare with its tables.

F1 3+2i EXE EXE
F1 2,p/3 EXE EXE
F1 1/2-3/4i EXE EXE
F1 r2,-3p/4 EXE EXE
F1 F2 RIGHT RIGHT EXE 1+2i EXE 3 EXE
F1 F3 RIGHT RIGHT RIGHT RIGHT RIGHT RIGHT RIGHT EXE 1 EXE -p/4 EXE p/2 EXE
F1 F4 EXE 1 EXE -i EXE
F1 F4 RIGHT RIGHT RIGHT EXE 1+2i EXE -3 EXE
SHOT check_list
F4
SHOT check_info_1
DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN
SHOT check_info_2
DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN
SHOT check_info_3
DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN DOWN
SHOT check_info_4
EXIT
F6
SHOT check_plot_all
EXIT F5 F5

# The shapes, one at a time.
F1 3+2i EXE EXE
F6 SHOT check_shape_point EXIT F5 F5
F1 3+2i EXE RIGHT EXE
F6 SHOT check_shape_point_noline EXIT F5 F5
F1 F2 EXE 1+2i EXE 3 EXE
F6 SHOT check_shape_circle EXIT F5 F5
F1 F2 RIGHT EXE 1+2i EXE 3 EXE
F6 SHOT check_shape_disc_strict EXIT F5 F5
F1 F2 RIGHT RIGHT RIGHT RIGHT EXE 1+2i EXE 3 EXE
F6 SHOT check_shape_exterior EXIT F5 F5
F1 F3 EXE 1 EXE p/3 EXE
F6 SHOT check_shape_halfline EXIT F5 F5
F1 F3 RIGHT EXE 0 EXE p/2 EXE
F6 SHOT check_shape_wedge_lt EXIT F5 F5
F1 F3 RIGHT RIGHT RIGHT RIGHT RIGHT RIGHT RIGHT EXE 1 EXE -p/4 EXE p/2 EXE
F6 SHOT check_shape_wedge_range EXIT F5 F5
F1 F4 EXE 1 EXE -i EXE
F6 SHOT check_shape_bisector EXIT F5 F5
F1 F4 RIGHT RIGHT EXE 3 EXE -1+2i EXE
F6 SHOT check_shape_halfplane EXIT F5 F5

# Crowded names, and dots near the edges of the plot keep their names on it.
F1 1 EXE RIGHT EXE
F1 1.1 EXE RIGHT EXE
F1 1+0.1i EXE RIGHT EXE
F1 1.1+0.1i EXE RIGHT EXE
F1 0.9 EXE RIGHT EXE
F1 1-0.1i EXE RIGHT EXE
F6 SHOT edge_crowded_points
F2 F2 F2 F2
SHOT edge_crowded_points_zoomed
EXIT F5 F5
F1 4+2i EXE EXE
F1 -4+2i EXE EXE
F1 -4-2i EXE EXE
F1 4-2i EXE EXE
F6 SHOT edge_four_corners
F2
SHOT edge_four_corners_in
RIGHT RIGHT
SHOT edge_panned_near_right
UP UP
SHOT edge_panned_near_top
EXIT F5 F5
